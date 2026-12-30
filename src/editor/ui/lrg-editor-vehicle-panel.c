/* lrg-editor-vehicle-panel.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorVehiclePanel.
 *
 * It is about the selected vehicle, or the only one of the level.  Its file and what is
 * wrong with it are read again when the level has been still for a moment; while the
 * level plays, the graphs take a reading twenty times a second.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#define LRG_EDITOR_PANEL_INTERNAL
#include "lrg-editor-vehicle-panel.h"
#include "lrg-editor-app-private.h"
#include "lrg-editor-console-panel.h"
#include "lrg-editor-rows-private.h"
#include "lrg-editor-vehicle-tune-private.h"
#include "../lrg-editor-vehicle-private.h"
#include "../lrg-editor-server-params-private.h"
#include "../lrg-editor-server-private.h"
#include "../lrg-editor-server-vehicle-private.h"
#include "../lrg-editor-vehicle-setup-private.h"
#include "../../core/lrg-math3d.h"
#include "../../ui/lrg-checkbox.h"
#include "../../ui/lrg-combo-box.h"
#include "../../ui/lrg-custom-widget.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-label.h"
#include "../../ui/lrg-scroll-box.h"
#include "../../ui/lrg-spin-box.h"
#include "../../ui/lrg-vbox.h"
#include "../../ui/lrg-wrap-box.h"

#define PANEL_KEY "lrg-editor-vehicle-panel"
#define N_PAGES   8
#define STILL_FOR (200000)       /* us without a change before the vehicle is looked at again */
#define READ_US   (50000)        /* us between two readings */
#define HISTORY   200u           /* readings: ten seconds */
#define WHEELS    (LRG_MOTOR_VEHICLE_AXLES * 2u)
#define CORNERS   32u            /* of a wheel drawn as a line */

static const gchar *const page_names[N_PAGES] = { "file", "systems", "engine", "drive", "check", "faults", "crash", "tune" };
static const gchar *const page_labels[N_PAGES] = { "File", "Systems", "Engine", "Drive", "Check", "Faults", "Crash", "Tune" };

typedef enum
{
	PLOT_TORQUE,
	PLOT_POWER,
	PLOT_SPEED,
	PLOT_REVS,
	PLOT_LOAD,
	PLOT_SLIP,
	PLOT_CRASH,
	N_PLOTS
} PlotKind;

/* One reading of the vehicle that plays. */
typedef struct
{
	gfloat speed;                /* km/h */
	gfloat rpm;
	gint   gear;
	gfloat load[WHEELS];         /* kN */
	gfloat slip[WHEELS];         /* 0 to 1, whichever way */
} Reading;

typedef struct
{
	LrgEditorVehiclePanel *panel;
	PlotKind               kind;
} Plot;

/* A system: a check box, what it is and who says so, and a way to say nothing again. */
typedef struct
{
	const gchar *system;
	LrgWidget   *check;
	LrgWidget   *clear;
	LrgWidget   *note;
} SystemRow;

struct _LrgEditorVehiclePanel
{
	LrgContainer           parent_instance;

	LrgEditorApp          *app;          /* weak */
	LrgWorld3DRenderer    *runtime;      /* weak */
	gulong                 overlay_id;
	LrgDebugDraw          *draw;

	LrgEditorVehiclePage   page;
	gboolean               lines;

	/* what is known of the vehicle */
	gchar                 *guid;         /* its node, NULL for none */
	LrgMotorVehicleDef    *def;          /* NULL: its file cannot be read */
	LrgMotorVehicleSpec    spec;
	gchar                 *file;
	gchar                 *trouble;      /* why there is no def */
	GArray                *findings;     /* EditorVehicleFinding */
	guint                  changed;      /* counts changes of the level */
	guint                  known_of;     /* the one all this is of, 0 for none */
	gint64                 since;        /* us: when it changed last */
	guint                  parts_of;     /* of the switches, which others may change */
	gboolean               filled;       /* the widgets show it */

	/* while it plays */
	Reading                past[HISTORY];
	guint                  n_past;
	gint64                 read_at;
	LrgMotorReading        now;
	LrgMotorWheel          wheels[WHEELS];

	/* widgets */
	gboolean               syncing;      /* what changes now is not the user's doing */
	LrgWidget             *top;
	LrgWidget             *title;
	LrgWidget             *page_chips[N_PAGES];
	LrgWidget             *lines_chip;
	LrgWidget             *scroll;
	LrgWidget             *pages[N_PAGES];
	LrgWidget             *facts;
	LrgComboBox           *preset;
	GArray                *systems;      /* SystemRow */
	LrgWidget             *peaks;
	LrgWidget             *driving;
	LrgWidget             *drive_note;
	LrgWidget             *wheel_rows;
	LrgWidget             *plots[N_PLOTS];
	LrgWidget             *problems;
	LrgWidget             *fault_note;
	LrgWidget             *mend;
	LrgWidget             *faults;
	gchar                **fault_names;  /* what the rows are about, NULL for none */

	/* the crash hall */
	LrgCrashTestSetup      setup;
	LrgCrashTest          *hall;         /* after a test of this vehicle, else NULL */
	GArray                *before;       /* gfloat: the curve of the test before, NULL for none */
	LrgSpinBox            *crash_speed;
	LrgSpinBox            *crash_overlap;
	LrgComboBox           *crash_side;
	LrgComboBox           *crash_from;
	LrgComboBox           *crash_into;
	LrgWidget             *crash_yields;
	LrgWidget             *crash_belted;
	LrgWidget             *crash_go;
	LrgWidget             *crash_note;
	LrgWidget             *crash_rows;

	EditorVehicleTune     *tune;         /* the page Tune; it goes with that */
};

G_DEFINE_FINAL_TYPE (LrgEditorVehiclePanel, lrg_editor_vehicle_panel, LRG_TYPE_CONTAINER)

GType
lrg_editor_vehicle_page_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_EDITOR_VEHICLE_PAGE_FILE, "LRG_EDITOR_VEHICLE_PAGE_FILE", "file" },
			{ LRG_EDITOR_VEHICLE_PAGE_SYSTEMS, "LRG_EDITOR_VEHICLE_PAGE_SYSTEMS", "systems" },
			{ LRG_EDITOR_VEHICLE_PAGE_ENGINE, "LRG_EDITOR_VEHICLE_PAGE_ENGINE", "engine" },
			{ LRG_EDITOR_VEHICLE_PAGE_DRIVE, "LRG_EDITOR_VEHICLE_PAGE_DRIVE", "drive" },
			{ LRG_EDITOR_VEHICLE_PAGE_CHECK, "LRG_EDITOR_VEHICLE_PAGE_CHECK", "check" },
			{ LRG_EDITOR_VEHICLE_PAGE_FAULTS, "LRG_EDITOR_VEHICLE_PAGE_FAULTS", "faults" },
			{ LRG_EDITOR_VEHICLE_PAGE_CRASH, "LRG_EDITOR_VEHICLE_PAGE_CRASH", "crash" },
			{ LRG_EDITOR_VEHICLE_PAGE_TUNE, "LRG_EDITOR_VEHICLE_PAGE_TUNE", "tune" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgEditorVehiclePage", values));
	}
	return (GType) type;
}

/* ==========================================================================
 * The vehicle
 * ========================================================================== */

static LrgEditor *
editor_of (LrgEditorVehiclePanel *self)
{
	return self->app != NULL ? self->app->editor : NULL;
}

static LrgWorld3D *
playing_world (LrgEditorVehiclePanel *self)
{
	if (self->app == NULL || self->app->play == NULL || !lrg_editor_play_session_is_playing (self->app->play))
		return NULL;
	return lrg_editor_play_session_get_world3d (self->app->play);
}

static LrgNode *
selected_vehicle (LrgEditorVehiclePanel *self)
{
	LrgEditor *editor = editor_of (self);

	return editor != NULL && lrg_editor_get_level (editor) != NULL ? editor_vehicle_of (lrg_editor_selection_get_primary (lrg_editor_get_selection (editor))) : NULL;
}

/* The selected one, or the one that was looked at last, or the only one. */
static LrgNode *
current_vehicle (LrgEditorVehiclePanel *self)
{
	LrgNode              *node = selected_vehicle (self);
	g_autoptr(GPtrArray)  all = NULL;

	if (node != NULL || editor_of (self) == NULL || lrg_editor_get_level (editor_of (self)) == NULL)
		return node;
	node = self->guid != NULL ? lrg_editor_find_node (editor_of (self), self->guid) : NULL;
	if (node != NULL && editor_vehicle_desc (node, NULL) != NULL)
		return node;
	all = editor_vehicle_in_level (editor_of (self));
	return all->len == 1 ? g_ptr_array_index (all, 0) : NULL;
}

static void
queue_viewports (LrgEditorVehiclePanel *self)
{
	guint i;

	if (self->app == NULL || self->app->viewport_split == NULL)
		return;
	for (i = 0; i < LRG_EDITOR_VIEW_MAX_VIEWPORTS; i++)
	{
		LrgEditorViewportPanel *vp = lrg_editor_viewport_split_get_panel (self->app->viewport_split, i);

		if (vp != NULL)
			lrg_editor_viewport_panel_queue_render (vp);
	}
}

static void
forget (LrgEditorVehiclePanel *self)
{
	g_clear_pointer (&self->guid, g_free);
	g_clear_pointer (&self->file, g_free);
	g_clear_pointer (&self->trouble, g_free);
	g_clear_pointer (&self->findings, g_array_unref);
	g_clear_object (&self->def);
	self->filled = FALSE;
}

/* Reads all there is to know of a vehicle that stands. */
static void
look_at (LrgEditorVehiclePanel *self,
         LrgNode               *node)
{
	const gchar       *project = editor_app_base_dir (self->app);
	g_autofree gchar  *guid = node != NULL ? g_strdup (lrg_node_get_guid (node)) : NULL;
	g_autoptr(GError)  error = NULL;

	if (g_strcmp0 (guid, self->guid) != 0)
	{
		self->n_past = 0;
		g_clear_object (&self->hall);
		g_clear_pointer (&self->before, g_array_unref);
	}
	forget (self);
	self->guid = g_steal_pointer (&guid);
	self->known_of = self->changed;
	self->parts_of = lrg_substance_parts_get_generation ();
	if (node != NULL)
	{
		self->def = editor_vehicle_load (editor_of (self), project, node, &self->file, &error);
		if (self->def != NULL)
			lrg_motor_vehicle_def_get_spec (self->def, &self->spec);
		else
			self->trouble = g_strdup (error->message);
	}
	self->findings = editor_vehicle_check (editor_of (self), project, NULL);
	editor_vehicle_tune_look (self->tune, node, self->def, FALSE);
	queue_viewports (self);
}

/* Swapped: the signals it hears have different arguments. */
static void
on_level_changed (LrgEditorVehiclePanel *self)
{
	self->changed++;
	self->since = g_get_monotonic_time ();
}

static void
read_playing (LrgEditorVehiclePanel *self,
              LrgWorld3D            *world)
{
	LrgMotorVehicleComponent *component = self->guid != NULL ? editor_vehicle_playing (world, self->guid) : NULL;
	LrgMotorVehicle          *vehicle = component != NULL && self->def != NULL ? lrg_motor_vehicle_component_get_vehicle (component) : NULL;
	Reading                  *to;
	guint                     i;

	if (vehicle == NULL)
		return;
	if (self->n_past == HISTORY)
	{
		memmove (self->past, self->past + 1, (HISTORY - 1u) * sizeof (Reading));
		self->n_past--;
	}
	to = &self->past[self->n_past++];
	memset (to, 0, sizeof *to);
	lrg_motor_vehicle_read (vehicle, &self->now);
	to->speed = (gfloat) (self->now.speed * 3.6);
	to->rpm = (gfloat) self->now.rpm;
	to->gear = self->now.gear;
	for (i = 0; i < WHEELS && lrg_motor_vehicle_get_wheel (vehicle, i / 2u, i % 2u, &self->wheels[i]); i++)
	{
		to->load[i] = (gfloat) (self->wheels[i].load / 1000.0);
		to->slip[i] = (gfloat) MIN (fabs (self->wheels[i].slip), 1.0);
	}
}

/* Once a frame, whichever panel is shown. */
void
editor_vehicle_panel_tick (LrgEditorApp *app)
{
	LrgEditorVehiclePanel *self = lrg_editor_vehicle_panel_find (app);
	const gint64           now = g_get_monotonic_time ();
	LrgNode               *node;
	LrgWorld3D            *world;
	gboolean               other;

	if (self == NULL)
		return;
	/* lines need the file, whichever panel is shown */
	if (!editor_app_panel_is_shown (app, LRG_EDITOR_VEHICLE_PANEL_ID) && !(self->lines && selected_vehicle (self) != NULL))
		return;
	node = current_vehicle (self);
	other = g_strcmp0 (node != NULL ? lrg_node_get_guid (node) : NULL, self->guid) != 0;
	if (lrg_editor_get_level (app->editor) == NULL)
	{
		if (self->guid != NULL)
			forget (self);
		return;
	}
	if (other || (self->known_of != self->changed && now - self->since >= STILL_FOR))
		look_at (self, node);
	if (self->parts_of != lrg_substance_parts_get_generation ())
	{
		self->parts_of = lrg_substance_parts_get_generation ();
		self->filled = FALSE;
	}
	world = playing_world (self);
	editor_vehicle_tune_step (self->tune, world != NULL && self->guid != NULL ? editor_vehicle_playing (world, self->guid) : NULL);
	if (world == NULL)
	{
		/* what it did last stays to be read until it plays again */
		self->read_at = 0;
		return;
	}
	if (self->read_at == 0)
		self->n_past = 0;
	if (now - self->read_at < READ_US || lrg_editor_play_session_get_state (app->play) != LRG_EDITOR_PLAY_STATE_PLAYING)
		return;
	self->read_at = now;
	read_playing (self, world);
	if (self->lines && selected_vehicle (self) != NULL)
		queue_viewports (self);
}

/* ==========================================================================
 * Colours
 * ========================================================================== */

/* One for each wheel; from the fifth on they begin again. */
static GrlColor
wheel_color (guint wheel)
{
	static const GrlColor colors[] = {
		{ 57, 135, 229, 255 }, { 226, 96, 48, 255 }, { 27, 165, 116, 255 }, { 150, 120, 235, 255 }
	};

	return colors[wheel % G_N_ELEMENTS (colors)];
}

/* ==========================================================================
 * The lists
 * ========================================================================== */

/* "wheel" for one, "front left" for a name with dashes */
static gchar *
words_of (gchar *name)
{
	return g_strdelimit (name, "-_", ' ');
}

static gboolean
burns (const LrgMotorVehicleSpec *spec)
{
	return spec->power != LRG_MOTOR_POWER_ELECTRIC && spec->power != LRG_MOTOR_POWER_NONE;
}

static gboolean
has_battery (const LrgMotorVehicleSpec *spec)
{
	return spec->power == LRG_MOTOR_POWER_ELECTRIC || spec->power == LRG_MOTOR_POWER_HYBRID;
}

static void
fill_facts (LrgEditorVehiclePanel *self,
            LrgNode               *node)
{
	const LrgMotorVehicleSpec *spec = &self->spec;
	LrgWidget                 *rows = self->facts;
	guint                      i;

	editor_rows_begin (rows);
	if (self->def != NULL)
	{
		gfloat            centre[3];
		const gdouble     mass = lrg_motor_vehicle_def_get_mass (self->def, centre, NULL);
		const gchar      *aids = editor_air_word (editor_vehicle_desc (node, NULL), "aids", "");
		g_autofree gchar *base = g_path_get_basename (self->file);

		(void) editor_rows_add (rows, "File", NULL, "%s", base);
		(void) editor_rows_add (rows, "Mass", NULL, "%.0f kg", mass);
		(void) editor_rows_add (rows, "Balance", NULL, "%.2f m %s, %.2f m up", fabs ((gdouble) centre[0]), centre[0] < 0.0f ? "back" : "ahead", (gdouble) centre[1]);
		(void) editor_rows_add (rows, "Drives", NULL, "%s", editor_vehicle_layout (spec));
		for (i = 0; i < spec->n_axles; i++)
		{
			const LrgMotorAxleSpec *axle = &spec->axles[i];
			g_autofree gchar       *name = editor_vehicle_wheel_name (i, spec->n_axles, 0);
			g_autofree gchar       *text = NULL;
			gdouble                 radius;
			EditorRow              *row;

			(void) editor_vehicle_hub_height (axle, &radius);
			*strrchr (name, '-') = '\0';
			text = g_strdup_printf (g_ascii_isdigit (*name) ? "Axle %s" : "%s axle", name);
			text[0] = g_ascii_toupper (text[0]);
			row = editor_rows_add (rows, text, NULL, "%s%.2f m wide, tires %.0f cm", axle->twin > 0.0 ? "twin, " : "", axle->suspension.track, 200.0 * radius);
			row->dot = wheel_color (axle->driven ? 1u : 0u);
		}
		if (spec->n_axles > 1)
			(void) editor_rows_add (rows, "Wheelbase", NULL, "%.2f m", spec->axles[0].along - spec->axles[spec->n_axles - 1u].along);
		if (burns (spec))
			(void) editor_rows_add (rows, "Engine", NULL, "%s, %.1f l%s", sp_nick (LRG_TYPE_COMBUSTION_KIND, (gint) spec->engine.kind), spec->engine.displacement,
			                        spec->engine.boost > 0.0 ? ", turbo" : "");
		if (has_battery (spec))
		{
			(void) editor_rows_add (rows, "Electric motor", NULL, "%.0f N m, %.0f kW", spec->motor.peak_torque, spec->motor.peak_power / 1000.0);
			(void) editor_rows_add (rows, "Battery", NULL, "%.*f kWh", spec->motor.energy < 10.0 ? 1 : 0, spec->motor.energy);
		}
		if (spec->power == LRG_MOTOR_POWER_ELECTRIC)
			(void) editor_rows_add (rows, "Gearbox", NULL, "%s", "one fixed gear");
		else if (spec->power == LRG_MOTOR_POWER_NONE)
			(void) editor_rows_add (rows, "Engine", NULL, "%s", "none: a trailer");
		else
			(void) editor_rows_add (rows, "Gearbox", NULL, "%s, %u gears", sp_nick (LRG_TYPE_GEARBOX_KIND, (gint) spec->gearbox.kind), spec->gearbox.n_forward);
		if (burns (spec))
			(void) editor_rows_add (rows, "Tank", NULL, "%.0f l", spec->tank);
		(void) editor_rows_add (rows, "Aids", NULL, "%s", *aids != '\0' ? aids : "as the file says");
	}
	editor_rows_end (rows);

	/* the most of all that drives it, found as finely as a reader wants to know it */
	editor_rows_begin (self->peaks);
	if (self->def != NULL)
	{
		gdouble best[2] = { 0.0, 0.0 };
		gdouble where[2] = { 0.0, 0.0 };
		gdouble rpm;
		gdouble low;
		gdouble high;

		editor_vehicle_revs (spec, &low, &high);
		for (rpm = low; rpm <= high; rpm += 25.0)
		{
			const gdouble torque = editor_vehicle_torque (spec, rpm, NULL);
			const gdouble watts = torque * rpm * G_PI / 30.0;

			if (torque > best[0])
			{
				best[0] = torque;
				where[0] = rpm;
			}
			if (watts > best[1])
			{
				best[1] = watts;
				where[1] = rpm;
			}
		}
		(void) editor_rows_add (self->peaks, "Most torque", NULL, "%.0f N m at %.0f rpm", best[0], where[0]);
		(void) editor_rows_add (self->peaks, "Most power", NULL, "%.0f kW at %.0f rpm", best[1] / 1000.0, where[1]);
		if (burns (spec))
			(void) editor_rows_add (self->peaks, "Idles at", NULL, "%.0f rpm", low);
		(void) editor_rows_add (self->peaks, "Is cut at", NULL, "%.0f rpm", high);
		for (i = 0; burns (spec) && i < spec->gearbox.n_forward; i++)
		{
			g_autofree gchar *name = g_strdup_printf ("Gear %u", i + 1u);

			(void) editor_rows_add (self->peaks, name, NULL, "%.2f to 1", spec->gearbox.forward[i]);
		}
	}
	editor_rows_end (self->peaks);

	editor_rows_begin (self->problems);
	for (i = 0; self->findings != NULL && i < self->findings->len; i++)
	{
		static const gdouble        hues[] = { 0.0, 0.66, 1.0 };
		const EditorVehicleFinding *finding = &g_array_index (self->findings, EditorVehicleFinding, i);

		editor_rows_add (self->problems, finding->text, finding->guid, "%s", "")->dot = editor_ramp (hues[finding->weight]);
	}
	editor_rows_end (self->problems);
}

static void
fill_systems (LrgEditorVehiclePanel *self,
              LrgNode               *node)
{
	guint i;

	self->syncing = TRUE;
	lrg_widget_set_enabled (LRG_WIDGET (self->preset), node != NULL);
	if (node != NULL)
		lrg_combo_box_set_selected (self->preset, (gint) editor_vehicle_get_preset (node));
	for (i = 0; i < self->systems->len; i++)
	{
		SystemRow          *row = &g_array_index (self->systems, SystemRow, i);
		g_autofree gchar   *meaning = lrg_substance_part_describe (row->system, NULL);
		g_autofree gchar   *cost = lrg_substance_part_describe_cost (row->system);
		g_autofree gchar   *what = NULL;
		g_autofree gchar   *text = NULL;
		const gchar        *who = "";
		LrgSubstanceSwitch  own = LRG_SUBSTANCE_SWITCH_UNSAID;
		const gboolean      on = node != NULL && editor_vehicle_decide (editor_of (self), editor_app_base_dir (self->app), node, row->system, &who, &own);

		/* in a list of all switches it says that it is one of vehicles; here all are */
		what = g_strdup (meaning == NULL ? "" : g_str_has_prefix (meaning, "vehicles: ") ? meaning + 10 : meaning);
		what[0] = g_ascii_toupper (what[0]);
		lrg_checkbox_set_checked (LRG_CHECKBOX (row->check), on);
		lrg_widget_set_enabled (row->check, node != NULL);
		lrg_widget_set_visible (row->clear, own != LRG_SUBSTANCE_SWITCH_UNSAID);
		text = g_strdup_printf ("%s%s%s%s%s%s%s.", node == NULL ? "" : on ? "On, says " : "Off, ", node == NULL ? "" : *who == '\0' ? "nobody says anything" : on ? "" : "says ",
		                        who, node != NULL ? ". " : "", what, cost != NULL ? ". It costs " : "", cost != NULL ? cost : "");
		editor_note_set (row->note, text);
	}
	self->syncing = FALSE;
}

static const gchar *
gear_word (gint   gear,
           gchar *out,
           gsize  size)
{
	if (gear == 0)
		return "N";
	g_snprintf (out, size, gear < 0 ? "R%d" : "%d", ABS (gear));
	return out;
}

static void
fill_driving (LrgEditorVehiclePanel *self)
{
	const gboolean known = self->n_past > 0 && self->def != NULL;
	const gboolean playing = playing_world (self) != NULL;
	gchar          gear[8];
	gdouble        low;
	gdouble        high;
	guint          i;

	editor_note_set (self->drive_note, playing ? known ? "" : "This vehicle does not play. Check says why."
	                                            : known ? "What it did last. Play the level to see it go on." : "Play the level: its speed, revs and wheels are shown here.");
	editor_rows_begin (self->driving);
	if (known)
	{
		(void) editor_rows_add (self->driving, "Speed", NULL, "%.0f km/h", self->now.speed * 3.6);
		editor_vehicle_revs (&self->spec, &low, &high);
		editor_rows_add (self->driving, burns (&self->spec) ? "Engine" : "Motor", NULL, "%.0f rpm%s", self->now.rpm, self->now.running ? "" : ", off")->bar = (gfloat) (self->now.rpm / high);
		(void) editor_rows_add (self->driving, "Gear", NULL, "%s", gear_word (self->now.gear, gear, sizeof gear));
		if (burns (&self->spec))
			(void) editor_rows_add (self->driving, "Fuel", NULL, "%.1f l", self->now.fuel);
		if (has_battery (&self->spec))
		{
			const gdouble watts = self->now.battery_power;

			editor_rows_add (self->driving, "Charge", NULL, "%.1f %%", 100.0 * self->now.charge)->bar = (gfloat) self->now.charge;
			(void) editor_rows_add (self->driving, "Motor torque", NULL, "%.0f N m%s", fabs (self->now.motor_torque), self->now.motor_torque < -0.5 ? ", brakes" : "");
			(void) editor_rows_add (self->driving, "Battery", NULL, "%s %.1f kW", watts < 0.0 ? "takes" : "gives", fabs (watts) / 1000.0);
		}
	}
	editor_rows_end (self->driving);
	editor_rows_begin (self->wheel_rows);
	for (i = 0; known && i < self->spec.n_axles * 2u; i++)
	{
		const LrgMotorWheel *wheel = &self->wheels[i];
		g_autofree gchar    *name = words_of (editor_vehicle_wheel_name (i / 2u, self->spec.n_axles, i % 2u));
		EditorRow           *row;

		name[0] = g_ascii_toupper (name[0]);
		if (wheel->on_ground)
			row = editor_rows_add (self->wheel_rows, name, NULL, "%.1f kN, slip %.0f %%", wheel->load / 1000.0, 100.0 * fabs (wheel->slip));
		else
			row = editor_rows_add (self->wheel_rows, name, NULL, "%s", "in the air");
		row->dot = wheel_color (i);
		row->bar = (gfloat) CLAMP (wheel->grip, 0.0, 1.0);
	}
	editor_rows_end (self->wheel_rows);
	for (i = PLOT_SPEED; i <= PLOT_SLIP; i++)
		lrg_widget_set_visible (self->plots[i], known);
}

/* the one that plays of the vehicle that is shown, or NULL */
static LrgMotorVehicleComponent *
playing_one (LrgEditorVehiclePanel *self)
{
	LrgWorld3D               *world = playing_world (self);
	LrgMotorVehicleComponent *component = world != NULL && self->guid != NULL ? editor_vehicle_playing (world, self->guid) : NULL;

	return component != NULL && lrg_motor_vehicle_component_get_def (component) != NULL ? component : NULL;
}

/* Each part that can break, by its system.  They are of the vehicle that plays: the level
 * has no broken cars. */
static void
fill_faults (LrgEditorVehiclePanel *self)
{
	LrgMotorVehicleComponent *component = playing_one (self);
	const gchar              *last = "";
	gsize                     size = 0;
	guint                     broken = 0;
	guint                     i;

	g_clear_pointer (&self->fault_names, g_strfreev);
	if (component != NULL)
		self->fault_names = lrg_motor_vehicle_component_list_faults (component);
	editor_rows_begin (self->faults);
	for (i = 0; self->fault_names != NULL && self->fault_names[i] != NULL; i++)
	{
		const gchar      *name = self->fault_names[i];
		const gchar      *part = strchr (name, '/') + 1;
		const gdouble     amount = lrg_motor_vehicle_component_get_fault (component, name);
		g_autofree gchar *text = NULL;
		EditorRow        *row;

		if (strncmp (last, name, size) != 0 || size == 0)
		{
			g_autofree gchar *system = g_strndup (name, (gsize) (part - name) - 1);

			system[0] = g_ascii_toupper (system[0]);
			(void) editor_rows_add (self->faults, system, NULL, "%s", "");
			last = name;
			size = (gsize) (part - name);
		}
		text = g_strconcat ("   ", part, NULL);
		if (amount > 0.001)
			row = editor_rows_add (self->faults, text, NULL, "%.0f %%", 100.0 * amount);
		else
			row = editor_rows_add (self->faults, text, NULL, "%s", "well");
		/* 0 is a heading */
		row->id = i + 1;
		row->dot = editor_ramp (0.33 + 0.67 * amount);
		row->bar = amount > 0.001 ? (gfloat) amount : -1.0f;
		broken += amount > 0.001 ? 1 : 0;
	}
	editor_rows_end (self->faults);
	lrg_widget_set_enabled (self->mend, component != NULL && i > 0);
	if (component == NULL)
		editor_note_set (self->fault_note, "Play the level: then every part that can break is listed here, and a click breaks it.");
	else if (i == 0)
		editor_note_set (self->fault_note, "Nothing of this vehicle can break: switch its systems on at the page Systems.");
	else
	{
		g_autofree gchar *text = g_strdup_printf ("%u of %u broken. A click breaks a part a little, another one all of it, a third puts in a new one. The level itself stays as it is.", broken, i);

		editor_note_set (self->fault_note, text);
	}
}

static void
on_fault (guint    id,
          gpointer user_data)
{
	LrgEditorVehiclePanel    *self = user_data;
	LrgMotorVehicleComponent *component = playing_one (self);
	const gchar              *name;
	gdouble                   amount;

	if (component == NULL || id == 0 || self->fault_names == NULL || id > g_strv_length (self->fault_names))
		return;
	name = self->fault_names[id - 1];
	amount = lrg_motor_vehicle_component_get_fault (component, name);
	/* what breaks at once, as a fuse, has no middle */
	(void) lrg_motor_vehicle_component_set_fault (component, name, amount < 0.001 ? 0.6 : amount < 0.99 ? 1.0 : 0.0, NULL);
	fill_faults (self);
}

static void
on_mend (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorVehiclePanel    *self = user_data;
	LrgMotorVehicleComponent *component = playing_one (self);

	if (component != NULL)
		lrg_motor_vehicle_component_repair (component);
	fill_faults (self);
}

/* What the last crash test says: how hard, how much shorter, who is hurt, what broke. */
static void
fill_crash (LrgEditorVehiclePanel *self)
{
	static const gchar *const sides[4] = { "Front", "Rear", "Left", "Right" };
	static const gchar *const seats[LRG_OCCUPANT_SEAT_LAST] = { "Driver", "Passenger" };
	const gchar * const      *broken;
	LrgWidget                *rows = self->crash_rows;
	LrgCrashTestResult        is;
	EditorRow                *row;
	guint                     i;

	lrg_widget_set_enabled (self->crash_go, self->def != NULL);
	lrg_widget_set_enabled (LRG_WIDGET (self->crash_from), self->setup.overlap < 1.0);
	lrg_widget_set_visible (self->plots[PLOT_CRASH], self->hall != NULL);
	editor_rows_begin (rows);
	if (self->hall != NULL)
	{
		lrg_crash_test_get_result (self->hall, &is);
		(void) editor_rows_add (rows, "Hardest", NULL, "%.0f g", is.hardest);
		(void) editor_rows_add (rows, "On average", NULL, "%.0f g for %.0f ms", is.mean, 1000.0 * is.lasted);
		if (fabs (is.back) >= 0.1)
			(void) editor_rows_add (rows, is.back > 0.0 ? "Comes back with" : "Goes on with", NULL, "%.0f km/h", 3.6 * fabs (is.back));
		for (i = 0; i < 4; i++)
			if (fabs (is.crush[i]) >= 0.005)
				(void) editor_rows_add (rows, sides[i], NULL, "%.2f m shorter", is.crush[i]);
		for (i = 0; i < LRG_OCCUPANT_SEAT_LAST; i++)
		{
			/* a trailer has nobody in it */
			if (!(is.people[i].hic15 > 0.0))
				continue;
			row = editor_rows_add (rows, seats[i], NULL, "risk %.0f %%, HIC %.0f, chest %.0f g", 100.0 * is.risk[i], is.people[i].hic15, is.people[i].chest);
			row->dot = editor_ramp (0.33 + 0.67 * is.risk[i]);
		}
		broken = lrg_crash_test_get_broken (self->hall);
		for (i = 0; broken[i] != NULL; i++)
		{
			const gdouble     amount = lrg_crash_test_get_amount (self->hall, broken[i]);
			const gchar      *part = strchr (broken[i], '/');
			g_autofree gchar *name = words_of (g_strdup (part != NULL ? part + 1 : broken[i]));

			name[0] = g_ascii_toupper (name[0]);
			row = editor_rows_add (rows, name, NULL, "%.0f %% broken", 100.0 * amount);
			row->dot = editor_ramp (0.33 + 0.67 * amount);
		}
	}
	editor_rows_end (rows);
}

static gboolean
crash_it (LrgMotorVehicleDef       *def,
          const LrgCrashTestSetup  *setup,
          LrgCrashTest            **out,
          GError                  **error)
{
	g_autoptr(LrgCrashTest) hall = lrg_crash_test_new (def);

	if (!lrg_crash_test_run (hall, setup, error))
		return FALSE;
	*out = g_steal_pointer (&hall);
	return TRUE;
}

/* Takes @hall; the test before stays to be compared with. */
static void
keep_crash (LrgEditorVehiclePanel *self,
            LrgCrashTest          *hall)
{
	const gfloat *was;
	guint         n = 0;

	g_clear_pointer (&self->before, g_array_unref);
	was = self->hall != NULL ? lrg_crash_test_get_curve (self->hall, &n) : NULL;
	if (was != NULL)
	{
		self->before = g_array_new (FALSE, FALSE, sizeof (gfloat));
		g_array_append_vals (self->before, was, n);
	}
	g_clear_object (&self->hall);
	self->hall = hall;
}

static void
on_crash_go (LrgWidget *chip,
             gpointer   user_data)
{
	LrgEditorVehiclePanel *self = user_data;
	LrgCrashTest          *hall = NULL;
	g_autoptr(GError)      error = NULL;

	if (self->def == NULL)
		return;
	if (crash_it (self->def, &self->setup, &hall, &error))
	{
		keep_crash (self, hall);
		editor_note_set (self->crash_note, self->before != NULL ? "Pale: the test before this one." : "");
	}
	else
		editor_note_set (self->crash_note, error->message);
	fill_crash (self);
}

/* The widgets show the setup, after somebody else changed it. */
static void
show_setup (LrgEditorVehiclePanel *self)
{
	self->syncing = TRUE;
	lrg_spin_box_set_value (self->crash_speed, self->setup.speed * 3.6);
	lrg_spin_box_set_value (self->crash_overlap, 100.0 * self->setup.overlap);
	lrg_combo_box_set_selected (self->crash_side, (gint) self->setup.side);
	lrg_combo_box_set_selected (self->crash_from, self->setup.from_right ? 1 : 0);
	lrg_combo_box_set_selected (self->crash_into, (gint) self->setup.obstacle);
	lrg_checkbox_set_checked (LRG_CHECKBOX (self->crash_yields), self->setup.yields);
	lrg_checkbox_set_checked (LRG_CHECKBOX (self->crash_belted), self->setup.belted);
	self->syncing = FALSE;
}

/* Swapped: the widgets tell it with different arguments. */
static void
on_setup (LrgEditorVehiclePanel *self)
{
	if (self->syncing || self->crash_belted == NULL)
		return;
	self->setup.speed = lrg_spin_box_get_value (self->crash_speed) / 3.6;
	self->setup.overlap = CLAMP (lrg_spin_box_get_value (self->crash_overlap) / 100.0, 0.1, 1.0);
	self->setup.side = (LrgCrashSide) MAX (lrg_combo_box_get_selected (self->crash_side), 0);
	self->setup.from_right = lrg_combo_box_get_selected (self->crash_from) == 1;
	self->setup.obstacle = (LrgCrashObstacle) MAX (lrg_combo_box_get_selected (self->crash_into), 0);
	self->setup.yields = lrg_checkbox_get_checked (LRG_CHECKBOX (self->crash_yields));
	self->setup.belted = lrg_checkbox_get_checked (LRG_CHECKBOX (self->crash_belted));
}

static void
sync_widgets (LrgEditorVehiclePanel *self)
{
	LrgNode          *node;
	g_autofree gchar *title = NULL;
	guint             i;

	if (self->scroll == NULL || self->app == NULL)
		return;
	node = self->guid != NULL && editor_of (self) != NULL ? lrg_editor_find_node (editor_of (self), self->guid) : NULL;
	if (node != NULL && editor_vehicle_desc (node, NULL) == NULL)
		node = NULL;
	for (i = 0; i < N_PAGES; i++)
	{
		editor_chip_set_checked (self->page_chips[i], (guint) self->page == i);
		lrg_widget_set_visible (self->pages[i], (guint) self->page == i);
	}
	editor_chip_set_checked (self->lines_chip, self->lines);
	if (node == NULL)
		title = g_strdup ("Select a vehicle. Create > Vehicles adds one.");
	else if (self->def == NULL)
		title = g_strdup (self->trouble);
	else
		title = g_strdup_printf ("%s: %s", lrg_node_get_name (node), lrg_motor_vehicle_def_get_name (self->def) != NULL ? lrg_motor_vehicle_def_get_name (self->def) : "a vehicle");
	editor_note_set (self->title, title);
	if (!self->filled)
	{
		self->filled = TRUE;
		fill_facts (self, node);
		fill_systems (self, node);
		for (i = PLOT_TORQUE; i <= PLOT_POWER; i++)
			lrg_widget_set_visible (self->plots[i], self->def != NULL);
	}
	fill_driving (self);
	if (self->page == LRG_EDITOR_VEHICLE_PAGE_FAULTS)
		fill_faults (self);
	if (self->page == LRG_EDITOR_VEHICLE_PAGE_CRASH)
		fill_crash (self);
}

/* ==========================================================================
 * Curves
 * ========================================================================== */

static void
plot_measure (LrgCustomWidget     *widget,
              gfloat               avail_width,
              gfloat               avail_height,
              LrgCustomWidgetSize *size,
              gpointer             user_data)
{
	const Plot *plot = user_data;

	size->width = 160.0f;
	size->height = plot->kind <= PLOT_POWER || plot->kind == PLOT_CRASH ? 104.0f : 76.0f;
}

typedef struct
{
	LrgPaintList *list;
	gfloat        x;
	gfloat        y;
	gfloat        width;
	gfloat        height;
	gfloat        low;
	gfloat        high;
} Field;

static gfloat
height_of (const Field *field,
           gfloat       value)
{
	return field->y + field->height * (1.0f - (CLAMP (value, field->low, field->high) - field->low) / (field->high - field->low));
}

/* @values: one each @stride bytes; @span: as many as fill the width. */
static void
paint_curve (const Field    *field,
             const gfloat   *values,
             gsize           stride,
             guint           n,
             guint           span,
             const GrlColor *color)
{
	guint i;

	for (i = 1; i < n; i++)
	{
		const gfloat a = *(const gfloat *) ((const guint8 *) values + (i - 1u) * stride);
		const gfloat b = *(const gfloat *) ((const guint8 *) values + i * stride);

		lrg_paint_list_line (field->list, field->x + field->width * (gfloat) (i - 1u) / (gfloat) (span - 1u), height_of (field, a),
		                     field->x + field->width * (gfloat) i / (gfloat) (span - 1u), height_of (field, b), 1.75f, color);
	}
}

static void
plot_paint (LrgCustomWidget *widget,
            LrgPaintList    *list,
            gfloat           x,
            gfloat           y,
            gfloat           width,
            gfloat           height,
            gpointer         user_data)
{
	const Plot            *plot = user_data;
	LrgEditorVehiclePanel *self = plot->panel;
	LrgTheme              *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	const gfloat           fs = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL);
	const GrlColor        *muted = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT_MUTED);
	const GrlColor        *accent = lrg_theme_get_color (theme, LRG_THEME_COLOR_ACCENT);
	GrlFont               *font = lrg_theme_get_ui_font (theme);
	GrlColor               track = *lrg_theme_get_color (theme, LRG_THEME_COLOR_TRACK);
	GrlColor               grid = *muted;
	Field                  field;
	g_autofree gchar      *text = NULL;
	guint                  i;
	guint                  w;

	if (self->def == NULL)
		return;
	track.a = (guint8) (track.a / 2);
	grid.a = (guint8) (grid.a / 4);
	lrg_paint_list_rect (list, x, y, width, height, lrg_theme_get_metric (theme, LRG_THEME_METRIC_CORNER_RADIUS), &track);
	field.list = list;
	field.x = x + 6.0f;
	field.y = y + fs + 9.0f;
	field.width = width - 12.0f;
	field.height = height - fs - 15.0f;
	field.low = 0.0f;
	field.high = 1.0f;

	if (plot->kind <= PLOT_POWER)
	{
		gdouble     low;
		gdouble     limit;
		gfloat      values[97];
		gfloat      helps[97];
		gfloat      most = 0.0f;
		guint       step;
		const guint n = G_N_ELEMENTS (values);

		editor_vehicle_revs (&self->spec, &low, &limit);
		/* a motor turns so fast that a line each 1000 turns is a fence */
		step = limit > 10000.0 ? 2u : 1u;
		field.height -= fs + 3.0f;
		for (i = 0; i < n; i++)
		{
			const gdouble rpm = low + (limit - low) * i / (n - 1u);
			const gdouble by = plot->kind == PLOT_TORQUE ? 1.0 : rpm * G_PI / 30000.0;
			gdouble       motor;

			values[i] = (gfloat) (editor_vehicle_torque (&self->spec, rpm, &motor) * by);
			helps[i] = (gfloat) (motor * by);
			most = MAX (most, values[i]);
		}
		field.high = MAX (most * 1.05f, 1e-3f);
		/* a line each 1000 or 2000 turns, a number where there is room for it */
		for (i = step; i * 1000u < limit; i += step)
		{
			const gfloat  at = field.x + field.width * (gfloat) ((i * 1000.0 - low) / (limit - low));
			gchar         number[16];

			if (at < field.x)
				continue;
			lrg_paint_list_line (list, at, field.y, at, field.y + field.height, 1.0f, &grid);
			g_snprintf (number, sizeof number, "%u", i);
			if (at + fs < field.x + field.width)
				lrg_paint_list_text (list, font, number, at + 2.0f, field.y + field.height + 1.0f, fs, 0.0f, muted);
		}
		/* of a hybrid: both together, and what of it is the electric motor */
		if (self->spec.power == LRG_MOTOR_POWER_HYBRID)
		{
			const GrlColor blue = wheel_color (0);

			paint_curve (&field, helps, sizeof (gfloat), n, n, &blue);
		}
		paint_curve (&field, values, sizeof (gfloat), n, n, accent);
		text = g_strdup_printf ("%s, up to %.0f, by 1000 rpm%s", plot->kind == PLOT_TORQUE ? "Torque in N m" : "Power in kW", (gdouble) most,
		                        self->spec.power == LRG_MOTOR_POWER_HYBRID ? "; blue: the motor" : "");
	}
	else if (plot->kind == PLOT_CRASH)
	{
		const gfloat *curve = NULL;
		guint         n = 0;
		guint         shown;
		guint         was = self->before != NULL ? self->before->len : 0;

		if (self->hall == NULL || (curve = lrg_crash_test_get_curve (self->hall, &n)) == NULL)
			return;
		/* the blow, not the rest of the day */
		shown = MIN (n, LRG_CRASH_TEST_RATE * 3u / 10u);
		was = MIN (was, shown);
		field.height -= fs + 3.0f;
		field.high = 10.0f;
		for (i = 0; i < shown; i++)
			field.high = MAX (field.high, curve[i] * 1.05f);
		for (i = 0; i < was; i++)
			field.high = MAX (field.high, g_array_index (self->before, gfloat, i) * 1.05f);
		for (i = 1; i * LRG_CRASH_TEST_RATE / 20u < shown; i++)
		{
			const gfloat at = field.x + field.width * (gfloat) (i * LRG_CRASH_TEST_RATE / 20u) / (gfloat) (shown - 1u);
			gchar        number[16];

			lrg_paint_list_line (list, at, field.y, at, field.y + field.height, 1.0f, &grid);
			g_snprintf (number, sizeof number, "%u", i * 50u);
			if (at + 2.0f * fs < field.x + field.width)
				lrg_paint_list_text (list, font, number, at + 2.0f, field.y + field.height + 1.0f, fs, 0.0f, muted);
		}
		grid.a = (guint8) (grid.a * 2);
		if (was > 1)
			paint_curve (&field, &g_array_index (self->before, gfloat, 0), sizeof (gfloat), was, shown, &grid);
		paint_curve (&field, curve, sizeof (gfloat), shown, shown, accent);
		text = g_strdup_printf ("What slows it down in g, up to %.0f, by 50 ms", (gdouble) field.high / 1.05);
	}
	else if (self->n_past > 0)
	{
		const Reading *past = self->past;
		const guint    n = self->n_past;
		const Reading *last = &past[n - 1u];
		gchar          gear[8];

		switch (plot->kind)
		{
		case PLOT_SPEED:
			field.high = 20.0f;
			for (i = 0; i < n; i++)
			{
				field.high = MAX (field.high, past[i].speed);
				field.low = MIN (field.low, past[i].speed);
			}
			paint_curve (&field, &past[0].speed, sizeof (Reading), n, HISTORY, accent);
			text = g_strdup_printf ("Speed, 10 s: %.0f km/h, up to %.0f", (gdouble) last->speed, (gdouble) field.high);
			break;
		case PLOT_REVS:
		{
			gdouble low;
			gdouble high;

			editor_vehicle_revs (&self->spec, &low, &high);
			field.high = (gfloat) high;
			/* where the gear changes, and into which */
			for (i = 1; i < n; i++)
			{
				const gfloat at = field.x + field.width * (gfloat) i / (gfloat) (HISTORY - 1u);

				if (past[i].gear == past[i - 1u].gear)
					continue;
				lrg_paint_list_line (list, at, field.y, at, field.y + field.height, 1.0f, &grid);
				lrg_paint_list_text (list, font, gear_word (past[i].gear, gear, sizeof gear), at + 2.0f, field.y + field.height - fs, fs, 0.0f, muted);
			}
			paint_curve (&field, &past[0].rpm, sizeof (Reading), n, HISTORY, accent);
			text = g_strdup_printf ("Revs: %.0f rpm of %.0f, gear %s", (gdouble) last->rpm, (gdouble) field.high, gear_word (last->gear, gear, sizeof gear));
			break;
		}
		case PLOT_LOAD:
		case PLOT_SLIP:
		default:
		{
			const gboolean load = plot->kind == PLOT_LOAD;

			field.high = load ? 1.0f : 0.2f;
			for (i = 0; i < n; i++)
				for (w = 0; w < self->spec.n_axles * 2u; w++)
					field.high = MAX (field.high, load ? past[i].load[w] : past[i].slip[w]);
			for (w = 0; w < self->spec.n_axles * 2u; w++)
			{
				const GrlColor color = wheel_color (w);

				paint_curve (&field, load ? &past[0].load[w] : &past[0].slip[w], sizeof (Reading), n, HISTORY, &color);
			}
			text = load ? g_strdup_printf ("Load of each wheel, up to %.1f kN", (gdouble) field.high)
			            : g_strdup_printf ("Slip of each wheel, up to %.0f %%", 100.0 * (gdouble) field.high);
			break;
		}
		}
	}
	if (text != NULL)
		lrg_paint_list_text (list, font, text, x + 6.0f, y + 3.0f, fs, 0.0f, muted);
}

/* ==========================================================================
 * In the viewports
 * ========================================================================== */

/* Where the selected vehicle is: that of the world that plays while there is one.  No
 * size: its wheels have none but that of the file. */
static gboolean
frame_of (LrgEditorVehiclePanel *self,
          gfloat                 m[16])
{
	LrgNode    *node = self->lines && self->def != NULL ? selected_vehicle (self) : NULL;
	LrgWorld3D *world = playing_world (self);
	guint       k;
	guint       i;

	if (node == NULL || g_strcmp0 (lrg_node_get_guid (node), self->guid) != 0)
		return FALSE;
	if (world != NULL)
	{
		LrgMotorVehicleComponent *component = editor_vehicle_playing (world, self->guid);

		if (component == NULL)
			return FALSE;
		lrg_entity3d_get_world_matrix (lrg_component_get_entity (LRG_COMPONENT (component)), m);
	}
	else
		lrg_editor_node_get_world_matrix (node, m);
	for (k = 0; k < 3; k++)
	{
		const gfloat length = sqrtf (m[k * 4u] * m[k * 4u] + m[k * 4u + 1u] * m[k * 4u + 1u] + m[k * 4u + 2u] * m[k * 4u + 2u]);

		if (length < 1e-6f)
			return FALSE;
		for (i = 0; i < 3; i++)
			m[k * 4u + i] /= length;
	}
	return TRUE;
}

static GrlVector3
in_world (const gfloat *m,
          gdouble       x,
          gdouble       y,
          gdouble       z)
{
	const gfloat in[3] = { (gfloat) x, (gfloat) y, (gfloat) z };
	gfloat       p[3];
	GrlVector3   v;

	lrg_editor_math_transform_point (m, in, p);
	v.x = p[0];
	v.y = p[1];
	v.z = p[2];
	return v;
}

static void
line_in (LrgDebugDraw   *draw,
         const gfloat   *m,
         gdouble         ax,
         gdouble         ay,
         gdouble         az,
         gdouble         bx,
         gdouble         by,
         gdouble         bz,
         const GrlColor *color)
{
	const GrlVector3 a = in_world (m, ax, ay, az);
	const GrlVector3 b = in_world (m, bx, by, bz);

	lrg_debug_draw_line (draw, &a, &b, color, 0.0f);
}

guint
lrg_editor_vehicle_panel_record_overlay (LrgEditorVehiclePanel *self,
                                         LrgDebugDraw          *draw)
{
	static const GrlColor      mass_color = { 245, 200, 60, 255 };
	const LrgMotorVehicleSpec *spec = &self->spec;
	const GrlColor             plain = wheel_color (0);
	const GrlColor             driven = wheel_color (1);
	GrlVector3                 at;
	gfloat                     centre[3];
	gfloat                     m[16];
	guint                      i;
	guint                      k;
	guint                      c;

	g_return_val_if_fail (LRG_IS_EDITOR_VEHICLE_PANEL (self), 0);
	g_return_val_if_fail (LRG_IS_DEBUG_DRAW (draw), 0);

	lrg_debug_draw_clear (draw);
	/* what hangs on what is seen without any vehicle selected, but not in a level that plays:
	 * there it is seen by itself */
	if (self->lines && playing_world (self) == NULL)
	{
		editor_towing_draw (editor_of (self), draw);
		editor_drivers_draw (editor_of (self), draw);
	}
	if (!frame_of (self, m))
		return lrg_debug_draw_get_count (draw);
	lrg_debug_draw_push (draw);
	/* they are inside of the car */
	lrg_debug_draw_set_depth_test (draw, FALSE);
	lrg_debug_draw_set_thickness (draw, 2.0f);
	for (i = 0; i < spec->n_axles; i++)
	{
		const LrgMotorAxleSpec *axle = &spec->axles[i];
		const GrlColor         *color = axle->driven ? &driven : &plain;
		gdouble                 radius;
		const gdouble           hub = editor_vehicle_hub_height (axle, &radius);
		const gdouble           half = 0.5 * axle->suspension.track;
		const gdouble           road = hub - radius;

		line_in (draw, m, axle->along, hub, -half, axle->along, hub, half, color);
		/* its track, on the road, with an end at each side */
		line_in (draw, m, axle->along, road, -half, axle->along, road, half, color);
		for (k = 0; k < 2; k++)
			line_in (draw, m, axle->along - 0.1, road, k == 0 ? -half : half, axle->along + 0.1, road, k == 0 ? -half : half, color);
		for (k = 0; k < (axle->twin > 0.0 ? 4u : 2u); k++)
		{
			const gdouble z = (k % 2u == 0 ? -half : half) + (axle->twin > 0.0 ? (k < 2u ? -0.5 : 0.5) * axle->twin : 0.0);

			for (c = 0; c < CORNERS; c++)
			{
				const gdouble a = 2.0 * G_PI * c / CORNERS;
				const gdouble b = 2.0 * G_PI * (c + 1u) / CORNERS;

				line_in (draw, m, axle->along + radius * cos (a), hub + radius * sin (a), z, axle->along + radius * cos (b), hub + radius * sin (b), z, color);
			}
		}
	}
	if (spec->n_axles > 1)
		line_in (draw, m, spec->axles[0].along, 0.0, 0.0, spec->axles[spec->n_axles - 1u].along, 0.0, 0.0, &plain);
	(void) lrg_motor_vehicle_def_get_mass (self->def, centre, NULL);
	at = in_world (m, (gdouble) centre[0], (gdouble) centre[1], (gdouble) centre[2]);
	lrg_debug_draw_sphere (draw, &at, 0.08f, &mass_color, 0.0f);
	line_in (draw, m, (gdouble) centre[0], (gdouble) centre[1], (gdouble) centre[2], (gdouble) centre[0], 0.0, (gdouble) centre[2], &mass_color);
	lrg_debug_draw_pop (draw);
	return lrg_debug_draw_get_count (draw);
}

static void
on_runtime_draw_overlay (GObject  *runtime,
                         gpointer  view,
                         gpointer  user_data)
{
	LrgEditorVehiclePanel *self = LRG_EDITOR_VEHICLE_PANEL (user_data);

	if (!self->lines)
		return;
	if (lrg_editor_vehicle_panel_record_overlay (self, self->draw) > 0)
		lrg_debug_draw_draw_3d (self->draw);
	lrg_debug_draw_end_frame (self->draw);
}

guint
lrg_editor_vehicle_panel_paint (LrgEditorVehiclePanel *self,
                                LrgPaintList          *list,
                                LrgTheme              *theme,
                                const LrgEditorView   *view,
                                gfloat                 ox,
                                gfloat                 oy,
                                gfloat                 scale)
{
	const LrgMotorVehicleSpec *spec = &self->spec;
	g_autoptr(GArray)          taken = g_array_new (FALSE, FALSE, sizeof (gfloat));
	const GrlColor             ink = { 235, 235, 240, 255 };
	gfloat                     centre[3];
	gfloat                     m[16];
	gdouble                    mass;
	guint                      n = 0;
	guint                      i;

	g_return_val_if_fail (LRG_IS_EDITOR_VEHICLE_PANEL (self), 0);
	g_return_val_if_fail (list != NULL && theme != NULL && view != NULL, 0);

	if (!frame_of (self, m))
		return 0;
	mass = lrg_motor_vehicle_def_get_mass (self->def, centre, NULL);
	/* the mass, the wheelbase, then each track */
	for (i = 0; i < spec->n_axles + 2u; i++)
	{
		GrlVector3 v;
		gfloat     at[3];
		gfloat     x;
		gfloat     y;
		gchar      text[48];

		if (i == 0)
		{
			v = in_world (m, (gdouble) centre[0], (gdouble) centre[1], (gdouble) centre[2]);
			g_snprintf (text, sizeof text, "%.0f kg", mass);
		}
		else if (i == 1)
		{
			if (spec->n_axles < 2)
				continue;
			v = in_world (m, 0.5 * (spec->axles[0].along + spec->axles[spec->n_axles - 1u].along), 0.0, 0.0);
			g_snprintf (text, sizeof text, "%.2f m", spec->axles[0].along - spec->axles[spec->n_axles - 1u].along);
		}
		else
		{
			const LrgMotorAxleSpec *axle = &spec->axles[i - 2u];
			gdouble                 radius;
			const gdouble           hub = editor_vehicle_hub_height (axle, &radius);

			v = in_world (m, axle->along, hub - radius, 0.25 * axle->suspension.track);
			g_snprintf (text, sizeof text, "%.2f m", axle->suspension.track);
		}
		at[0] = v.x;
		at[1] = v.y;
		at[2] = v.z;
		if (lrg_editor_view_project (view, at, &x, &y, NULL) && editor_paint_reading (list, theme, text, &ink, ox + x * scale, oy + y * scale, taken))
			n++;
	}
	return n;
}

/* ==========================================================================
 * Pages, switches, actions
 * ========================================================================== */

LrgEditorVehiclePage
lrg_editor_vehicle_panel_get_page (LrgEditorVehiclePanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_VEHICLE_PANEL (self), LRG_EDITOR_VEHICLE_PAGE_FILE);
	return self->page;
}

void
lrg_editor_vehicle_panel_set_page (LrgEditorVehiclePanel *self,
                                   LrgEditorVehiclePage   page)
{
	g_return_if_fail (LRG_IS_EDITOR_VEHICLE_PANEL (self));
	g_return_if_fail ((guint) page < N_PAGES);

	self->page = page;
	sync_widgets (self);
}

gboolean
lrg_editor_vehicle_panel_get_lines (LrgEditorVehiclePanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_VEHICLE_PANEL (self), FALSE);
	return self->lines;
}

void
lrg_editor_vehicle_panel_set_lines (LrgEditorVehiclePanel *self,
                                    gboolean               lines)
{
	g_return_if_fail (LRG_IS_EDITOR_VEHICLE_PANEL (self));

	self->lines = lines ? TRUE : FALSE;
	sync_widgets (self);
	queue_viewports (self);
}

guint
lrg_editor_vehicle_panel_get_n_readings (LrgEditorVehiclePanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_VEHICLE_PANEL (self), 0);
	return self->n_past;
}

static void
on_page (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorVehiclePanel *self = user_data;
	guint                  i;

	for (i = 0; i < N_PAGES; i++)
		if (self->page_chips[i] == chip)
			lrg_editor_vehicle_panel_set_page (self, (LrgEditorVehiclePage) i);
}

static void
on_lines (LrgWidget *chip,
          gpointer   user_data)
{
	lrg_editor_vehicle_panel_set_lines (user_data, !((LrgEditorVehiclePanel *) user_data)->lines);
}

static void
on_check (LrgWidget *chip,
          gpointer   user_data)
{
	LrgEditorVehiclePanel *self = user_data;

	if (self->app != NULL && lrg_editor_get_level (editor_of (self)) != NULL)
		look_at (self, current_vehicle (self));
	lrg_editor_vehicle_panel_set_page (self, LRG_EDITOR_VEHICLE_PAGE_CHECK);
}

static void
set_system (LrgEditorVehiclePanel *self,
            const gchar           *system,
            LrgSubstanceSwitch     state)
{
	LrgNode           *node = current_vehicle (self);
	g_autoptr(GError)  error = NULL;

	if (node != NULL && !editor_vehicle_set_system (editor_of (self), editor_app_base_dir (self->app), node, system, state, &error))
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "%s", error->message);
	self->filled = FALSE;
}

static void
on_system (LrgCheckbox *check,
           gboolean     checked,
           gpointer     user_data)
{
	LrgEditorVehiclePanel *self = user_data;

	if (!self->syncing)
		set_system (self, g_object_get_data (G_OBJECT (check), "vehicle-system"), checked ? LRG_SUBSTANCE_SWITCH_ON : LRG_SUBSTANCE_SWITCH_OFF);
}

static void
on_clear_system (LrgWidget *chip,
                 gpointer   user_data)
{
	set_system (user_data, g_object_get_data (G_OBJECT (chip), "vehicle-system"), LRG_SUBSTANCE_SWITCH_UNSAID);
}

static void
set_preset (LrgEditorVehiclePanel *self,
            LrgVehiclePreset       preset)
{
	LrgNode *node = current_vehicle (self);

	if (node != NULL)
		(void) editor_vehicle_set_preset (editor_of (self), node, preset);
	self->filled = FALSE;
}

static void
on_preset (LrgComboBox *combo,
           gpointer     user_data)
{
	LrgEditorVehiclePanel *self = user_data;

	if (!self->syncing && lrg_combo_box_get_selected (combo) >= 0)
		set_preset (self, (LrgVehiclePreset) lrg_combo_box_get_selected (combo));
}

static void
a_show (gpointer data)
{
	LrgEditorVehiclePanel *self = data;

	if (self->app != NULL)
		editor_app_show_panel (self->app, LRG_EDITOR_VEHICLE_PANEL_ID);
}

static void
a_check (gpointer data)
{
	a_show (data);
	on_check (NULL, data);
}

static void
a_lines (gpointer data)
{
	on_lines (NULL, data);
}

static gboolean
lines_checked (gpointer data)
{
	return ((LrgEditorVehiclePanel *) data)->lines;
}

static gboolean
has_vehicle (gpointer data)
{
	return current_vehicle (data) != NULL;
}

static gboolean
has_level (gpointer data)
{
	return editor_of (data) != NULL && lrg_editor_get_level (editor_of (data)) != NULL;
}

/* An action with something to say beside the panel. */
typedef struct
{
	LrgEditorVehiclePanel *panel;
	gchar                 *item;     /* to create */
	LrgVehiclePreset       preset;
} Doing;

static void
doing_free (gpointer data)
{
	g_free (((Doing *) data)->item);
	g_free (data);
}

static gboolean
doing_has_level (gpointer data)
{
	return has_level (((Doing *) data)->panel);
}

static gboolean
doing_has_vehicle (gpointer data)
{
	return has_vehicle (((Doing *) data)->panel);
}

static void
a_create (gpointer data)
{
	Doing   *doing = data;
	LrgNode *node = doing->panel->app != NULL ? editor_app_create_node_kind (doing->panel->app, doing->item, NULL) : NULL;

	if (node != NULL)
		lrg_editor_select (editor_of (doing->panel), node, FALSE);
}

static void
a_preset (gpointer data)
{
	set_preset (((Doing *) data)->panel, ((Doing *) data)->preset);
}

static gboolean
preset_checked (gpointer data)
{
	LrgNode *node = current_vehicle (((Doing *) data)->panel);

	return node != NULL && editor_vehicle_get_preset (node) == ((Doing *) data)->preset;
}

/* ==========================================================================
 * Methods
 * ========================================================================== */

static LrgEditorVehiclePanel *
panel_of (gpointer   user_data,
          GError   **error)
{
	LrgEditorVehiclePanel *self = lrg_editor_vehicle_panel_find (LRG_EDITOR_APP (user_data));

	if (self == NULL)
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "No Vehicle panel");
	return self;
}

/* vehicle.show {page?, lines?} */
static JsonNode *
m_show (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorVehiclePanel *self = panel_of (user_data, error);
	gint                   page = self != NULL ? (gint) self->page : 0;
	gboolean               lines = self != NULL && self->lines;
	JsonObject            *o;

	if (self == NULL || !sp_enum (params, "page", LRG_TYPE_EDITOR_VEHICLE_PAGE, &page, error) || !sp_bool (params, "lines", &lines, error))
		return NULL;
	/* what is shown next is true */
	if (lrg_editor_get_level (editor_of (self)) != NULL)
		look_at (self, current_vehicle (self));
	lrg_editor_vehicle_panel_set_lines (self, lines);
	lrg_editor_vehicle_panel_set_page (self, (LrgEditorVehiclePage) page);
	editor_app_show_panel (LRG_EDITOR_APP (user_data), LRG_EDITOR_VEHICLE_PANEL_ID);
	o = json_object_new ();
	json_object_set_string_member (o, "page", page_names[self->page]);
	json_object_set_boolean_member (o, "lines", self->lines);
	return sp_node (o);
}

/* The vehicle that a request is about, in the world that plays. */
static LrgMotorVehicleComponent *
playing_of (LrgEditorVehiclePanel  *self,
            JsonObject             *params,
            LrgNode               **out_node,
            GError                **error)
{
	LrgNode                  *node = editor_vehicle_named (editor_of (self), params, error);
	LrgWorld3D               *world = playing_world (self);
	LrgMotorVehicleComponent *component;

	if (node == NULL)
		return NULL;
	*out_node = node;
	if (world == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "The level does not play in 3D: start it with play.start");
		return NULL;
	}
	component = editor_vehicle_playing (world, lrg_node_get_guid (node));
	if (component == NULL || lrg_motor_vehicle_component_get_def (component) == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "'%s' does not drive: see vehicle.problems", lrg_node_get_name (node));
		return NULL;
	}
	return component;
}

static void
set_number (JsonObject  *o,
            const gchar *key,
            gdouble      v)
{
	json_object_set_double_member (o, key, editor_vehicle_rounded (v));
}

/* what the driver has switched on, beside the pedals: the name of the parameter, the
 * property, and its range; one from 0 to -1 is true or false */
static const struct { const gchar *key; const gchar *property; gdouble least; gdouble most; gboolean whole; } knobs[] = {
	{ "hazard", "hazard", 0.0, -1.0, FALSE }, { "horn", "horn", 0.0, -1.0, FALSE }, { "washer", "washer", 0.0, -1.0, FALSE },
	{ "recirculate", "recirculate", 0.0, -1.0, FALSE }, { "cooler", "cooler", 0.0, -1.0, FALSE }, { "rear_heater", "rear-heater", 0.0, -1.0, FALSE },
	{ "indicator", "indicator", -1.0, 1.0, TRUE }, { "wipers", "wipers", 0.0, 3.0, TRUE },
	{ "blower", "blower", 0.0, 1.0, FALSE }, { "warmth", "warmth", 0.0, 1.0, FALSE }, { "screen", "screen", 0.0, 1.0, FALSE }
};

static void
knobs_to_json (JsonObject               *with,
               LrgMotorVehicleComponent *component)
{
	guint i;
	gint  lights;

	g_object_get (component, "lights", &lights, NULL);
	json_object_set_string_member (with, "lights", sp_nick (LRG_TYPE_CAR_LIGHTS, lights));
	for (i = 0; i < G_N_ELEMENTS (knobs); i++)
	{
		g_auto(GValue) is = G_VALUE_INIT;

		if (knobs[i].most < knobs[i].least)
		{
			g_value_init (&is, G_TYPE_BOOLEAN);
			g_object_get_property (G_OBJECT (component), knobs[i].property, &is);
			json_object_set_boolean_member (with, knobs[i].key, g_value_get_boolean (&is));
			continue;
		}
		g_value_init (&is, G_TYPE_DOUBLE);
		g_object_get_property (G_OBJECT (component), knobs[i].property, &is);
		if (knobs[i].whole)
			json_object_set_int_member (with, knobs[i].key, (gint64) g_value_get_double (&is));
		else
			set_number (with, knobs[i].key, g_value_get_double (&is));
	}
}

/* What the gauges show, also of systems that are off. */
static JsonObject *
gauges_to_json (LrgMotorVehicleComponent *component)
{
	JsonObject    *o = json_object_new ();
	JsonArray     *a = json_array_new ();
	LrgCarReading  is;
	guint          i;

	if (lrg_motor_vehicle_component_read_car (component, &is))
	{
		g_autoptr(GFlagsClass) names = g_type_class_ref (LRG_TYPE_CAR_WARNING);

		set_number (o, "volts", is.volts);
		set_number (o, "battery", is.battery);
		set_number (o, "coolant", is.coolant);
		set_number (o, "oil_temperature", is.oil_temperature);
		set_number (o, "oil_pressure", is.oil_pressure);
		set_number (o, "brake_fluid", is.brake_fluid);
		set_number (o, "brake_heat", is.brake_heat);
		set_number (o, "cabin", is.cabin_temperature);
		set_number (o, "outside", is.outside_temperature);
		set_number (o, "clearness", is.clearness);
		for (i = 0; i < is.n_tires; i++)
			json_array_add_double_element (a, editor_vehicle_rounded (is.tire_pressure[i]));
		json_object_set_array_member (o, "tires", a);
		a = json_array_new ();
		for (i = 0; i < names->n_values; i++)
			if (names->values[i].value != 0 && (is.warnings & names->values[i].value) == names->values[i].value)
				json_array_add_string_element (a, names->values[i].value_nick);
	}
	json_object_set_array_member (o, "warnings", a);
	return o;
}

static JsonNode *
state_to_json (LrgNode                  *node,
               LrgMotorVehicleComponent *component)
{
	LrgMotorVehicle     *vehicle = lrg_motor_vehicle_component_get_vehicle (component);
	JsonObject          *o = json_object_new ();
	JsonObject          *with = json_object_new ();
	JsonArray           *a = json_array_new ();
	LrgMotorReading      now;
	LrgMotorVehicleSpec  spec;
	LrgMotorWheel        wheel;
	gfloat               throttle;
	gfloat               brake;
	gfloat               clutch;
	gfloat               steer;
	gfloat               hand_brake;
	gboolean             ignition;
	gboolean             starter;
	gint                 mode;
	guint                i;

	lrg_motor_vehicle_read (vehicle, &now);
	lrg_motor_vehicle_get_spec (vehicle, &spec);
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "name", lrg_node_get_name (node));
	set_number (o, "speed", now.speed);
	set_number (o, "kmh", now.speed * 3.6);
	set_number (o, "rpm", now.rpm);
	json_object_set_int_member (o, "gear", now.gear);
	json_object_set_boolean_member (o, "running", now.running);
	set_number (o, "torque", now.engine_torque);
	json_object_set_string_member (o, "power", sp_nick (LRG_TYPE_MOTOR_POWER, (gint) spec.power));
	if (burns (&spec))
		set_number (o, "fuel", now.fuel);
	if (has_battery (&spec))
	{
		set_number (o, "charge", now.charge);
		set_number (o, "motor_torque", now.motor_torque);
		set_number (o, "battery_power", now.battery_power);
	}
	set_number (o, "forward", now.forward);
	set_number (o, "aside", now.aside);

	g_object_get (component, "throttle", &throttle, "brake", &brake, "clutch", &clutch, "steer", &steer, "hand-brake", &hand_brake, "ignition", &ignition,
	              "starter", &starter, "mode", &mode, NULL);
	set_number (with, "throttle", (gdouble) throttle);
	set_number (with, "brake", (gdouble) brake);
	set_number (with, "clutch", (gdouble) clutch);
	set_number (with, "steer", (gdouble) steer);
	set_number (with, "hand_brake", (gdouble) hand_brake);
	json_object_set_boolean_member (with, "ignition", ignition);
	json_object_set_boolean_member (with, "starter", starter);
	json_object_set_string_member (with, "mode", sp_nick (LRG_TYPE_GEARBOX_MODE, mode));
	knobs_to_json (with, component);
	json_object_set_object_member (o, "controls", with);
	json_object_set_object_member (o, "gauges", gauges_to_json (component));

	for (i = 0; i < spec.n_axles * 2u && lrg_motor_vehicle_get_wheel (vehicle, i / 2u, i % 2u, &wheel); i++)
	{
		g_autofree gchar *name = editor_vehicle_wheel_name (i / 2u, spec.n_axles, i % 2u);
		JsonObject       *r = json_object_new ();

		json_object_set_string_member (r, "name", name);
		json_object_set_boolean_member (r, "on_ground", wheel.on_ground);
		set_number (r, "load", wheel.load);
		set_number (r, "slip", wheel.slip);
		set_number (r, "slip_degrees", wheel.slip_angle * 180.0 / G_PI);
		set_number (r, "grip_used", wheel.grip);
		set_number (r, "rpm", wheel.spin * 30.0 / G_PI);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "wheels", a);
	return sp_node (o);
}

/* vehicle.state {node?} */
static JsonNode *
m_state (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	LrgEditorVehiclePanel    *self = panel_of (user_data, error);
	LrgNode                  *node = NULL;
	LrgMotorVehicleComponent *component = self != NULL ? playing_of (self, params, &node, error) : NULL;

	return component != NULL ? state_to_json (node, component) : NULL;
}

/* vehicle.drive {node?, throttle?, brake?, clutch?, steer?, hand_brake?, ignition?, starter?, mode?, lights?,
 * and those of knobs}: what is not named stays as it is */
static JsonNode *
m_drive (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	static const struct { const gchar *key; const gchar *property; gdouble least; } pedals[] = {
		{ "throttle", "throttle", 0.0 }, { "brake", "brake", 0.0 }, { "clutch", "clutch", 0.0 }, { "hand_brake", "hand-brake", 0.0 }, { "steer", "steer", -1.0 }
	};
	static const gchar *const  keys[] = { "ignition", "starter" };
	LrgEditorVehiclePanel     *self = panel_of (user_data, error);
	LrgNode                   *node = NULL;
	LrgMotorVehicleComponent  *component = self != NULL ? playing_of (self, params, &node, error) : NULL;
	gdouble                    v[G_N_ELEMENTS (pedals)] = { 0.0 };
	gboolean                   on[G_N_ELEMENTS (keys)] = { FALSE };
	gdouble                    turned[G_N_ELEMENTS (knobs)] = { 0.0 };
	gint                       mode = 0;
	gint                       lights = 0;
	guint                      i;

	if (component == NULL)
		return NULL;
	/* all is read before anything is set */
	for (i = 0; i < G_N_ELEMENTS (pedals); i++)
		if (!sp_num (params, pedals[i].key, pedals[i].least, 1.0, &v[i], error))
			return NULL;
	for (i = 0; i < G_N_ELEMENTS (keys); i++)
		if (!sp_bool (params, keys[i], &on[i], error))
			return NULL;
	for (i = 0; i < G_N_ELEMENTS (knobs); i++)
	{
		gboolean yes = FALSE;

		if (knobs[i].most < knobs[i].least ? !sp_bool (params, knobs[i].key, &yes, error) : !sp_num (params, knobs[i].key, knobs[i].least, knobs[i].most, &turned[i], error))
			return NULL;
		if (knobs[i].most < knobs[i].least)
			turned[i] = yes ? 1.0 : 0.0;
		else if (knobs[i].whole && turned[i] != floor (turned[i]))
		{
			sp_bad (error, knobs[i].key, "a whole number");
			return NULL;
		}
	}
	if (!sp_enum (params, "mode", LRG_TYPE_GEARBOX_MODE, &mode, error))
		return NULL;
	/* lights=off is false to lrgeditorctl; true is what one drives with at night */
	if (sp_has (params, "lights") && json_node_get_value_type (json_object_get_member (params, "lights")) == G_TYPE_BOOLEAN)
		lights = json_object_get_boolean_member (params, "lights") ? LRG_CAR_LIGHTS_LOW : LRG_CAR_LIGHTS_OFF;
	else if (!sp_enum (params, "lights", LRG_TYPE_CAR_LIGHTS, &lights, error))
		return NULL;
	for (i = 0; i < G_N_ELEMENTS (pedals); i++)
		if (sp_has (params, pedals[i].key))
			g_object_set (component, pedals[i].property, v[i], NULL);
	for (i = 0; i < G_N_ELEMENTS (keys); i++)
		if (sp_has (params, keys[i]))
			g_object_set (component, keys[i], on[i], NULL);
	if (sp_has (params, "mode"))
		g_object_set (component, "mode", mode, NULL);
	if (sp_has (params, "lights"))
		g_object_set (component, "lights", lights, NULL);
	for (i = 0; i < G_N_ELEMENTS (knobs); i++)
		if (sp_has (params, knobs[i].key))
		{
			g_auto(GValue) to = G_VALUE_INIT;

			g_value_init (&to, knobs[i].most < knobs[i].least ? G_TYPE_BOOLEAN : G_TYPE_DOUBLE);
			if (G_VALUE_HOLDS_BOOLEAN (&to))
				g_value_set_boolean (&to, turned[i] > 0.5);
			else
				g_value_set_double (&to, turned[i]);
			g_object_set_property (G_OBJECT (component), knobs[i].property, &to);
		}
	return state_to_json (node, component);
}

/* vehicle.crash as the server has it (lrg-editor-server-vehicle.c), but that of the vehicle
 * that is shown here can be seen here too */
static JsonNode *
m_crash (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	LrgEditorVehiclePanel         *self = panel_of (user_data, error);
	LrgNode                       *node = self != NULL ? editor_vehicle_named (editor_of (self), params, error) : NULL;
	g_autoptr(LrgMotorVehicleDef)  def = NULL;
	g_autoptr(LrgCrashTest)        hall = NULL;
	g_autoptr(GError)              local = NULL;
	LrgCrashTestSetup              setup;
	JsonObject                    *o;

	lrg_crash_test_setup_init (&setup);
	if (node == NULL || !editor_vehicle_read_crash (params, &setup, error))
		return NULL;
	def = editor_vehicle_load (editor_of (self), editor_app_base_dir (self->app), node, NULL, &local);
	if (def == NULL || !crash_it (def, &setup, &hall, &local))
		return sp_fail (error, local);
	o = editor_vehicle_crash_to_json (hall);
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "name", lrg_node_get_name (node));
	if (g_strcmp0 (self->guid, lrg_node_get_guid (node)) == 0)
	{
		self->setup = setup;
		show_setup (self);
		keep_crash (self, g_steal_pointer (&hall));
		editor_note_set (self->crash_note, self->before != NULL ? "Pale: the test before this one." : "");
	}
	return sp_node (o);
}

/* vehicle.setup as the server has it; the page Tune reads the file again, and the vehicle
 * that plays has the setup too */
static JsonNode *
m_setup (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	LrgEditorVehiclePanel      *self = panel_of (user_data, error);
	LrgWorld3D                 *world = self != NULL ? playing_world (self) : NULL;
	LrgNode                    *node = NULL;
	g_autoptr(LrgVehicleSetup)  setup = NULL;
	JsonNode                   *answer = self != NULL ? editor_vehicle_setup_method (server, params, &node, &setup, error) : NULL;
	LrgMotorVehicleComponent   *playing;

	if (answer == NULL || setup == NULL)
		return answer;
	if (self->def != NULL && g_strcmp0 (self->guid, lrg_node_get_guid (node)) == 0)
		editor_vehicle_tune_look (self->tune, node, self->def, TRUE);
	playing = world != NULL ? editor_vehicle_playing (world, lrg_node_get_guid (node)) : NULL;
	json_object_set_boolean_member (json_node_get_object (answer), "playing", playing != NULL && lrg_motor_vehicle_component_set_setup (playing, setup, NULL));
	return answer;
}

/* vehicle.fault {node?, name?, amount?: 1, repair?}: breaks or mends a part of the vehicle
 * that plays, and tells all that is broken; repair comes first */
static JsonNode *
m_fault (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	LrgEditorVehiclePanel    *self = panel_of (user_data, error);
	LrgNode                  *node = NULL;
	LrgMotorVehicleComponent *component = self != NULL ? playing_of (self, params, &node, error) : NULL;
	g_autoptr(GError)         local = NULL;
	g_auto(GStrv)             names = NULL;
	const gchar              *name;
	gdouble                   amount = 1.0;
	gboolean                  repair = FALSE;
	JsonObject               *o;
	JsonObject               *broken;
	JsonArray                *a;
	guint                     i;

	if (component == NULL || !sp_str (params, "name", FALSE, &name, error) || !sp_num (params, "amount", 0.0, 1.0, &amount, error) || !sp_bool (params, "repair", &repair, error))
		return NULL;
	if (name == NULL && sp_has (params, "amount"))
	{
		sp_bad (error, "name", "given with amount");
		return NULL;
	}
	names = lrg_motor_vehicle_component_list_faults (component);
	/* a wrong name changes nothing, also with repair */
	if (name != NULL && !g_strv_contains ((const gchar * const *) names, name))
	{
		(void) lrg_motor_vehicle_component_set_fault (component, name, amount, &local);
		return sp_fail (error, local);
	}
	if (repair)
		lrg_motor_vehicle_component_repair (component);
	if (name != NULL && !lrg_motor_vehicle_component_set_fault (component, name, amount, &local))
		return sp_fail (error, local);
	o = json_object_new ();
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "name", lrg_node_get_name (node));
	broken = json_object_new ();
	a = json_array_new ();
	for (i = 0; names[i] != NULL; i++)
	{
		const gdouble is = lrg_motor_vehicle_component_get_fault (component, names[i]);

		if (is > 0.001)
			set_number (broken, names[i], is);
		json_array_add_string_element (a, names[i]);
	}
	json_object_set_object_member (o, "broken", broken);
	json_object_set_array_member (o, "can_break", a);
	return sp_node (o);
}

/* ==========================================================================
 * Widget
 * ========================================================================== */

static gboolean
lrg_editor_vehicle_panel_step (LrgWidget *widget,
                               gfloat     delta_time)
{
	LrgEditorVehiclePanel *self = LRG_EDITOR_VEHICLE_PANEL (widget);
	LrgWidgetClass        *parent = LRG_WIDGET_CLASS (lrg_editor_vehicle_panel_parent_class);
	const gboolean         busy = parent->step != NULL && parent->step (widget, delta_time);

	sync_widgets (self);
	return busy || playing_world (self) != NULL;
}

static void
lrg_editor_vehicle_panel_layout_children (LrgContainer *container)
{
	LrgEditorVehiclePanel *self = LRG_EDITOR_VEHICLE_PANEL (container);

	if (self->scroll != NULL)
		editor_panel_place_column (container, self->top, self->scroll, NULL);
}

static void
lrg_editor_vehicle_panel_dispose (GObject *object)
{
	LrgEditorVehiclePanel *self = LRG_EDITOR_VEHICLE_PANEL (object);

	if (self->app != NULL && g_object_get_data (G_OBJECT (self->app), PANEL_KEY) == self)
		g_object_set_data (G_OBJECT (self->app), PANEL_KEY, NULL);
	if (self->runtime != NULL && self->overlay_id != 0)
		g_signal_handler_disconnect (self->runtime, self->overlay_id);
	self->overlay_id = 0;
	g_clear_weak_pointer (&self->runtime);
	g_clear_weak_pointer (&self->app);
	g_clear_object (&self->draw);
	forget (self);
	g_clear_object (&self->hall);
	g_clear_pointer (&self->before, g_array_unref);
	self->scroll = NULL;
	G_OBJECT_CLASS (lrg_editor_vehicle_panel_parent_class)->dispose (object);
}

static void
lrg_editor_vehicle_panel_finalize (GObject *object)
{
	g_array_unref (LRG_EDITOR_VEHICLE_PANEL (object)->systems);
	g_strfreev (LRG_EDITOR_VEHICLE_PANEL (object)->fault_names);
	G_OBJECT_CLASS (lrg_editor_vehicle_panel_parent_class)->finalize (object);
}

static void
lrg_editor_vehicle_panel_class_init (LrgEditorVehiclePanelClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_vehicle_panel_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_vehicle_panel_finalize;
	LRG_WIDGET_CLASS (klass)->step = lrg_editor_vehicle_panel_step;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_editor_vehicle_panel_layout_children;
}

static void
lrg_editor_vehicle_panel_init (LrgEditorVehiclePanel *self)
{
	self->draw = lrg_debug_draw_new ();
	lrg_crash_test_setup_init (&self->setup);
	self->systems = g_array_new (FALSE, TRUE, sizeof (SystemRow));
	self->lines = TRUE;
	self->changed = 1;
}

static gpointer
add_to (gpointer box,
        gpointer child)
{
	lrg_container_add_child (LRG_CONTAINER (box), LRG_WIDGET (child));
	g_object_unref (child);
	return child;
}

static LrgWidget *
new_row (gpointer box,
         gfloat   spacing)
{
	LrgWidget *row = LRG_WIDGET (lrg_hbox_new ());

	lrg_container_set_spacing (LRG_CONTAINER (row), spacing);
	return add_to (box, row);
}

static void
build_systems (LrgEditorVehiclePanel *self,
               gpointer               page)
{
	/* in the order of LrgVehiclePreset */
	static const gchar *const  labels[] = { "As the level says", "Simple: none of them", "Standard", "Full: all of them" };
	const gchar * const       *systems = lrg_vehicle_system_list ();
	LrgWidget                 *row = new_row (page, 6.0f);
	LrgWidget                 *label = add_to (row, lrg_label_new ("Simulates"));
	guint                      i;

	lrg_widget_set_valign (label, LRG_ALIGN_CENTER);
	lrg_widget_set_min_size (label, 74.0f, 0.0f);
	self->preset = lrg_combo_box_new ();
	lrg_widget_set_name (LRG_WIDGET (self->preset), "vehicle-preset");
	lrg_widget_set_fill_weight (LRG_WIDGET (self->preset), 1.0f);
	for (i = 0; i < G_N_ELEMENTS (labels); i++)
		lrg_combo_box_append (self->preset, labels[i]);
	g_signal_connect_object (self->preset, "changed", G_CALLBACK (on_preset), self, 0);
	(void) add_to (row, self->preset);
	(void) add_to (page, editor_note_new ("vehicle-systems-title", "A box that you click is said for this vehicle alone, before its preset and the level."));
	for (i = 0; systems[i] != NULL; i++)
	{
		g_autofree gchar *title = words_of (g_strdup (systems[i]));
		g_autofree gchar *name = g_strconcat ("vehicle-system-", systems[i], NULL);
		g_autofree gchar *clear = g_strconcat ("vehicle-clear-", systems[i], NULL);
		g_autofree gchar *note = g_strconcat ("vehicle-note-", systems[i], NULL);
		SystemRow         is = { systems[i], NULL, NULL, NULL };

		title[0] = g_ascii_toupper (title[0]);
		row = new_row (page, 6.0f);
		is.check = add_to (row, lrg_checkbox_new (title));
		lrg_widget_set_name (is.check, name);
		lrg_widget_set_fill_weight (is.check, 1.0f);
		/* the list of the systems lives as long as the program */
		g_object_set_data (G_OBJECT (is.check), "vehicle-system", (gpointer) systems[i]);
		g_signal_connect_object (is.check, "toggled", G_CALLBACK (on_system), self, 0);
		is.clear = add_to (row, editor_chip_new (clear, LRG_ICON_NONE, "As Others Say", on_clear_system, self));
		g_object_set_data (G_OBJECT (is.clear), "vehicle-system", (gpointer) systems[i]);
		is.note = add_to (page, editor_note_new (note, ""));
		g_array_append_val (self->systems, is);
	}
}

static LrgWidget *
new_plot (LrgEditorVehiclePanel *self,
          gpointer               page,
          PlotKind               kind)
{
	static const LrgCustomWidgetFuncs funcs = { plot_measure, plot_paint, NULL, NULL, { NULL } };
	static const gchar *const         names[N_PLOTS] = { "vehicle-torque", "vehicle-power", "vehicle-speed", "vehicle-revs", "vehicle-load", "vehicle-slip", "vehicle-crash" };
	Plot                             *plot = g_new0 (Plot, 1);
	LrgWidget                        *widget = add_to (page, lrg_custom_widget_new ());

	plot->panel = self;
	plot->kind = kind;
	lrg_widget_set_name (widget, names[kind]);
	lrg_custom_widget_set_funcs (LRG_CUSTOM_WIDGET (widget), &funcs, plot, g_free);
	return widget;
}

/* Two of them share a row: the page has to leave room for what comes out. */
#define CRASH_LABEL 48.0f

static LrgSpinBox *
new_number (LrgEditorVehiclePanel *self,
            gpointer               row,
            const gchar           *name,
            const gchar           *title,
            gdouble                least,
            gdouble                most,
            gdouble                step)
{
	LrgWidget  *label = add_to (row, lrg_label_new (title));
	LrgSpinBox *box = lrg_spin_box_new_with_range (least, most, step);

	lrg_widget_set_valign (label, LRG_ALIGN_CENTER);
	lrg_widget_set_min_size (label, CRASH_LABEL, 0.0f);
	lrg_spin_box_set_digits (box, 0);
	lrg_widget_set_name (LRG_WIDGET (box), name);
	lrg_widget_set_fill_weight (LRG_WIDGET (box), 1.0f);
	g_signal_connect_object (box, "value-changed", G_CALLBACK (on_setup), self, G_CONNECT_SWAPPED);
	return add_to (row, box);
}

static LrgComboBox *
new_choice (LrgEditorVehiclePanel *self,
            gpointer               row,
            const gchar           *name,
            const gchar           *title,
            const gchar *const    *choices)
{
	LrgWidget   *label = add_to (row, lrg_label_new (title));
	LrgComboBox *box = lrg_combo_box_new ();
	guint        i;

	lrg_widget_set_valign (label, LRG_ALIGN_CENTER);
	lrg_widget_set_min_size (label, CRASH_LABEL, 0.0f);
	for (i = 0; choices[i] != NULL; i++)
		lrg_combo_box_append (box, choices[i]);
	lrg_widget_set_name (LRG_WIDGET (box), name);
	lrg_widget_set_fill_weight (LRG_WIDGET (box), 1.0f);
	g_signal_connect_object (box, "changed", G_CALLBACK (on_setup), self, G_CONNECT_SWAPPED);
	return add_to (row, box);
}

static void
build_crash (LrgEditorVehiclePanel *self,
             gpointer               page)
{
	/* in the orders of LrgCrashSide and LrgCrashObstacle */
	static const gchar *const sides[] = { "Front", "Rear", "Left side", "Right side", NULL };
	static const gchar *const froms[] = { "Left", "Right", NULL };
	static const gchar *const into[] = { "A wall", "A block that is free", "The same vehicle, coming", NULL };
	LrgWidget                *row;

	(void) add_to (page, editor_note_new ("vehicle-crash-title", "Its file is crashed in a hall of its own; the level stays as it is."));
	row = new_row (page, 8.0f);
	self->crash_speed = new_number (self, row, "vehicle-crash-speed", "km/h", 9.0, 216.0, 1.0);
	self->crash_overlap = new_number (self, row, "vehicle-crash-overlap", "% of it", 10.0, 100.0, 5.0);
	row = new_row (page, 8.0f);
	self->crash_side = new_choice (self, row, "vehicle-crash-side", "Hits by", sides);
	self->crash_from = new_choice (self, row, "vehicle-crash-from", "Part", froms);
	self->crash_into = new_choice (self, new_row (page, 8.0f), "vehicle-crash-into", "Into", into);
	row = new_row (page, 8.0f);
	self->crash_go = add_to (row, editor_chip_new ("vehicle-crash-go", LRG_ICON_PLAY, "Crash It", on_crash_go, self));
	self->crash_yields = add_to (row, lrg_checkbox_new ("Frame yields"));
	lrg_widget_set_name (self->crash_yields, "vehicle-crash-yields");
	self->crash_belted = add_to (row, lrg_checkbox_new ("Belts on"));
	lrg_widget_set_name (self->crash_belted, "vehicle-crash-belted");
	g_signal_connect_object (self->crash_yields, "toggled", G_CALLBACK (on_setup), self, G_CONNECT_SWAPPED);
	g_signal_connect_object (self->crash_belted, "toggled", G_CALLBACK (on_setup), self, G_CONNECT_SWAPPED);
	self->plots[PLOT_CRASH] = new_plot (self, page, PLOT_CRASH);
	self->crash_note = add_to (page, editor_note_new ("vehicle-crash-note", ""));
	self->crash_rows = add_to (page, editor_rows_new (self->app, "vehicle-crash-rows", "Nothing was crashed yet", FALSE));
	show_setup (self);
}

static void
build_pages (LrgEditorVehiclePanel *self,
             gpointer               content)
{
	guint i;

	for (i = 0; i < N_PAGES; i++)
	{
		self->pages[i] = add_to (content, lrg_vbox_new ());
		lrg_container_set_spacing (LRG_CONTAINER (self->pages[i]), 6.0f);
	}
	self->lines_chip = add_to (new_row (self->pages[0], 2.0f), editor_chip_new ("vehicle-lines", LRG_ICON_EYE, "Lines in the Viewport", on_lines, self));
	self->facts = add_to (self->pages[0], editor_rows_new (self->app, "vehicle-facts", "Nothing is known", FALSE));
	build_systems (self, self->pages[1]);
	self->plots[PLOT_TORQUE] = new_plot (self, self->pages[2], PLOT_TORQUE);
	self->plots[PLOT_POWER] = new_plot (self, self->pages[2], PLOT_POWER);
	self->peaks = add_to (self->pages[2], editor_rows_new (self->app, "vehicle-peaks", "Nothing is known", FALSE));
	self->drive_note = add_to (self->pages[3], editor_note_new ("vehicle-drive-note", ""));
	self->driving = add_to (self->pages[3], editor_rows_new (self->app, "vehicle-driving", "", FALSE));
	self->plots[PLOT_SPEED] = new_plot (self, self->pages[3], PLOT_SPEED);
	self->plots[PLOT_REVS] = new_plot (self, self->pages[3], PLOT_REVS);
	/* the rows are the key to the colours of the two plots under them */
	self->wheel_rows = add_to (self->pages[3], editor_rows_new (self->app, "vehicle-wheels", "", FALSE));
	self->plots[PLOT_LOAD] = new_plot (self, self->pages[3], PLOT_LOAD);
	self->plots[PLOT_SLIP] = new_plot (self, self->pages[3], PLOT_SLIP);
	(void) add_to (new_row (self->pages[4], 2.0f), editor_chip_new ("vehicle-check", LRG_ICON_REFRESH, "Look Again", on_check, self));
	self->problems = add_to (self->pages[4], editor_rows_new (self->app, "vehicle-problems", "Nothing is wrong with any vehicle", TRUE));
	self->fault_note = add_to (self->pages[5], editor_note_new ("vehicle-fault-note", ""));
	self->mend = add_to (new_row (self->pages[5], 2.0f), editor_chip_new ("vehicle-mend", LRG_ICON_REFRESH, "Repair Everything", on_mend, self));
	self->faults = add_to (self->pages[5], editor_rows_new (self->app, "vehicle-faults", "", FALSE));
	editor_rows_set_clicked (self->faults, on_fault, self);
	build_crash (self, self->pages[6]);
	self->tune = editor_vehicle_tune_new (self->app, self->pages[7]);
}

static void
add_actions (LrgEditorVehiclePanel *self,
             LrgEditorActions      *actions)
{
	static const struct { const gchar *id; const gchar *label; LrgVehiclePreset preset; } levels[] = {
		{ "vehicle.systems-unsaid", "Vehicle Simulates What the Level Says", LRG_VEHICLE_PRESET_UNSAID },
		{ "vehicle.systems-simple", "Vehicle Simulates No Systems", LRG_VEHICLE_PRESET_SIMPLE },
		{ "vehicle.systems-standard", "Vehicle Simulates the Standard Systems", LRG_VEHICLE_PRESET_STANDARD },
		{ "vehicle.systems-full", "Vehicle Simulates All Systems", LRG_VEHICLE_PRESET_FULL }
	};
	g_autoptr(GPtrArray) items = editor_vehicle_items ();
	guint                i;

	lrg_editor_actions_add (actions, "vehicle.show", "Vehicle Panel", "View", NULL, a_show, NULL, NULL, self);
	lrg_editor_actions_add (actions, "vehicle.check", "Check the Vehicles", "Level", NULL, a_check, has_level, NULL, self);
	lrg_editor_actions_add (actions, "vehicle.lines", "Show Axles and Wheels", "View", NULL, a_lines, NULL, lines_checked, self);
	for (i = 0; i < G_N_ELEMENTS (levels); i++)
	{
		Doing *doing = g_new0 (Doing, 1);

		doing->panel = self;
		doing->preset = levels[i].preset;
		/* owned by the panel */
		g_object_set_data_full (G_OBJECT (self), levels[i].id, doing, doing_free);
		lrg_editor_actions_add (actions, levels[i].id, levels[i].label, "Tools", NULL, a_preset, doing_has_vehicle, preset_checked, doing);
	}
	for (i = 0; i < items->len; i++)
	{
		const EditorVehicleItem *item = g_ptr_array_index (items, i);
		const gboolean           car = item->id != NULL && g_str_has_prefix (item->id, "vehicle-");
		g_autofree gchar        *id = NULL;
		g_autofree gchar        *label = NULL;
		Doing                   *doing;

		if (item->id == NULL)
			continue;
		id = g_strconcat ("vehicle.create-", car ? item->id + 8 : item->id, NULL);
		label = g_strdup_printf ("Create %s: %s", car ? "Vehicle" : g_str_has_prefix (item->id, "towing-") ? "for Towing" : "Drive Surface", item->label);
		doing = g_new0 (Doing, 1);
		doing->panel = self;
		doing->item = g_strdup (item->id);
		g_object_set_data_full (G_OBJECT (self), id, doing, doing_free);
		lrg_editor_actions_add (actions, id, label, "Create", NULL, a_create, doing_has_level, NULL, doing);
	}
}

LrgEditorVehiclePanel *
lrg_editor_vehicle_panel_new (LrgEditorApp *app)
{
	const LrgInsets        pad = { 8.0f, 6.0f, 8.0f, 4.0f };
	LrgEditorVehiclePanel *self;
	LrgWidget             *content;
	LrgWidget             *row;
	guint                  i;
	gboolean               first;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);

	self = g_object_new (LRG_TYPE_EDITOR_VEHICLE_PANEL, NULL);
	lrg_widget_set_name (LRG_WIDGET (self), "vehicle-panel");
	g_set_weak_pointer (&self->app, app);
	/* the first one is that of the editor: it alone has the actions, the methods and the
	 * lines, which would else be left with nobody when another one goes */
	first = g_object_get_data (G_OBJECT (app), PANEL_KEY) == NULL;
	if (first)
		g_object_set_data (G_OBJECT (app), PANEL_KEY, self);

	self->top = LRG_WIDGET (lrg_vbox_new ());
	lrg_container_set_spacing (LRG_CONTAINER (self->top), 4.0f);
	lrg_widget_set_margin (self->top, &pad);
	/* eight do not fit beside each other in a narrow panel */
	row = add_to (self->top, lrg_wrap_box_new ());
	lrg_container_set_spacing (LRG_CONTAINER (row), 2.0f);
	lrg_wrap_box_set_line_spacing (LRG_WRAP_BOX (row), 2.0f);
	for (i = 0; i < N_PAGES; i++)
	{
		g_autofree gchar *name = g_strconcat ("vehicle-page-", page_names[i], NULL);

		self->page_chips[i] = add_to (row, editor_chip_new (name, LRG_ICON_NONE, page_labels[i], on_page, self));
	}
	self->title = add_to (self->top, editor_note_new ("vehicle-title", ""));
	(void) add_to (self, self->top);

	content = LRG_WIDGET (lrg_vbox_new ());
	lrg_widget_set_margin (content, &pad);
	build_pages (self, content);
	self->scroll = LRG_WIDGET (lrg_scroll_box_new ());
	lrg_scroll_box_set_child (LRG_SCROLL_BOX (self->scroll), content);
	g_object_unref (content);
	(void) add_to (self, self->scroll);

	/* the editor may outlive the panel */
	g_signal_connect_object (app->editor, "changed", G_CALLBACK (on_level_changed), self, G_CONNECT_SWAPPED);
	g_signal_connect_object (app->editor, "level-replaced", G_CALLBACK (on_level_changed), self, G_CONNECT_SWAPPED);
	if (first && app->renderer != NULL && lrg_editor_scene_renderer_get_runtime_renderer (app->renderer) != NULL)
	{
		g_set_weak_pointer (&self->runtime, lrg_editor_scene_renderer_get_runtime_renderer (app->renderer));
		self->overlay_id = g_signal_connect (self->runtime, "draw-overlay", G_CALLBACK (on_runtime_draw_overlay), self);
	}
	if (first)
		add_actions (self, lrg_editor_app_get_actions (app));
	if (first && app->server != NULL)
	{
		lrg_editor_server_register_method (app->server, "vehicle.show", m_show, app, NULL);
		lrg_editor_server_register_method (app->server, "vehicle.state", m_state, app, NULL);
		lrg_editor_server_register_method (app->server, "vehicle.drive", m_drive, app, NULL);
		lrg_editor_server_register_method (app->server, "vehicle.fault", m_fault, app, NULL);
		lrg_editor_server_register_method (app->server, "vehicle.crash", m_crash, app, NULL);
		lrg_editor_server_register_method (app->server, "vehicle.setup", m_setup, app, NULL);
	}
	sync_widgets (self);
	return self;
}

LrgEditorVehiclePanel *
lrg_editor_vehicle_panel_find (LrgEditorApp *app)
{
	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);
	return g_object_get_data (G_OBJECT (app), PANEL_KEY);
}
