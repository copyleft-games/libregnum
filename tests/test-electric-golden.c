/* test-electric-golden.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Installations and machines by the check sums of their states: the same on every machine
 * and from one version to the next, unless a change means it.  Then LRG_UPDATE_GOLDEN=1
 * prints the new ones.
 */

#include <string.h>
#include <libregnum.h>

#define DT (1.0 / 60.0)

/* A house in which everything is used once: protection, cables that warm and one that
 * is far too thin, a lamp, a motor, low voltage, a battery, and logic. */
static const gchar house[] =
	"type: circuit\n"
	"parts:\n"
	"  grid:      { kind: source, volts: 230, ohms: 0.25 }\n"
	"  main:      { kind: residual, from: grid, amps: 0.03 }\n"
	"  light:     { kind: breaker, from: main, amps: 10 }\n"
	"  kitchen:   { kind: breaker, from: main, amps: 16, curve: c }\n"
	"  garage:    { kind: fuse, from: main, amps: 6 }\n"
	"  wall:      { kind: switch, from: light }\n"
	"  lamp:      { kind: lamp, from: wall, watts: 100 }\n"
	"  long:      { kind: cable, from: kitchen, to: socket, length: 25, area: 1.5 }\n"
	"  socket:    { kind: junction }\n"
	"  kettle:    { kind: heater, from: socket, watts: 2200 }\n"
	"  thin:      { kind: cable, from: grid, to: shed, length: 30, area: 0.5 }\n"
	"  shed:      { kind: junction }\n"
	"  stove:     { kind: heater, from: shed, watts: 9000, control: cold }\n"
	"  saw:       { kind: motor, from: garage, ohms: 2 }\n"
	"  bell:      { kind: transformer, from: light }\n"
	"  small:     { kind: load, from: bell, volts: 12, watts: 10 }\n"
	"  battery:   { kind: battery, volts: 12, watt-hours: 1, level: 0.9 }\n"
	"  torch:     { kind: lamp, from: battery, volts: 12, watts: 20 }\n"
	"controls:\n"
	"  cold:      { kind: below, inputs: thin.kelvin, value: 420, band: 5 }\n";

static void
add_to (GChecksum      *sum,
        LrgSimStateful *what)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(GBytes)         bytes = NULL;

	lrg_sim_stateful_save_state (what, buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);
	g_checksum_update (sum, g_bytes_get_data (bytes, NULL), (gssize) g_bytes_get_size (bytes));
}

/* Compares with what it was, or prints what it is. */
static void
hold (const gchar *name,
      const gchar *sum,
      const gchar *was)
{
	if (g_getenv ("LRG_UPDATE_GOLDEN") != NULL)
		g_print ("# %s \"%s\"\n", name, sum);
	else if (strcmp (sum, was) != 0)
		g_error ("%s is %s and was %s", name, sum, was);
}

static void
turn (LrgWiring   *w,
      const gchar *name,
      gboolean     closed)
{
	g_assert_true (lrg_wiring_set_closed (w, lrg_wiring_find (w, name), closed));
}

static LrgWiringReading
look (LrgWiring   *w,
      const gchar *name)
{
	LrgWiringReading r;

	g_assert_true (lrg_wiring_read (w, lrg_wiring_find (w, name), &r));
	return r;
}

/* Twenty minutes: switched, overloaded, cooled again. */
static void
test_house (void)
{
	g_autoptr(LrgWiring) w = lrg_wiring_new ();
	g_autoptr(GChecksum) sum = g_checksum_new (G_CHECKSUM_SHA256);
	g_autoptr(GError)    error = NULL;
	gdouble              warmest = 0.0;
	guint                switched = 0;
	guint                step;

	g_assert_true (lrg_wiring_load_data (w, house, NULL, NULL, &error));
	g_assert_no_error (error);
	for (step = 0; step < 2400; step++)
	{
		const gboolean was = look (w, "stove").closed;

		if (step % 97 == 40)
			turn (w, "wall", !look (w, "wall").closed);
		if (step % 211 == 100)
			g_assert_true (lrg_wiring_set_watts (w, lrg_wiring_find (w, "kettle"), 1500.0 + 10.0 * (step % 300)));
		/* the saw starts, runs, and is held */
		if (step % 400 == 50)
			g_assert_true (lrg_wiring_set_volts (w, lrg_wiring_find (w, "saw"), 215.0));
		if (step == 1800)
			g_assert_true (lrg_wiring_set_volts (w, lrg_wiring_find (w, "saw"), 0.0));
		lrg_wiring_step (w, 0.5);
		add_to (sum, LRG_SIM_STATEFUL (w));
		warmest = MAX (warmest, look (w, "thin").kelvin);
		switched += look (w, "stove").closed != was;
	}
	/* it is a test of something: a fuse went, a cable got hot, and logic switched */
	g_test_message ("warmest %.1f K, logic switched %u times, garage %s", warmest, switched, look (w, "garage").closed ? "closed" : "open");
	g_assert_cmpfloat (warmest, >, 350.0);
	g_assert_cmpuint (switched, >, 1);
	g_assert_false (look (w, "garage").closed);
	g_assert_cmpfloat (look (w, "battery").level, <, 0.9);
	hold ("house", g_checksum_get_string (sum), "d68ff6f6321a2b1d751415eb91fa6217f6c885823a377421e57b61baecb9761f");
}

static guint
shaft_of (LrgDriveTrain *train,
          gdouble        inertia,
          gdouble        friction,
          gdouble        load)
{
	g_autoptr(GError) error = NULL;
	LrgDriveShaft     shaft;
	guint             id;

	memset (&shaft, 0, sizeof shaft);
	shaft.inertia = inertia;
	shaft.friction = friction;
	shaft.drag = 0.001;
	shaft.load = load;
	shaft.load_speed = load > 0.0 ? 100.0 : 0.0;
	shaft.law = LRG_DRIVE_LAW_FAN;
	id = lrg_drive_train_add_shaft (train, &shaft, &error);
	g_assert_no_error (error);
	return id;
}

static guint
link_of (LrgDriveTrain    *train,
         LrgDriveLinkKind  kind,
         guint             a,
         guint             b,
         guint             c,
         gdouble           ratio,
         gdouble           most)
{
	g_autoptr(GError) error = NULL;
	LrgDriveLink      link;
	guint             id;

	memset (&link, 0, sizeof link);
	link.kind = kind;
	link.a = a;
	link.b = b;
	link.c = c;
	link.ratio = ratio;
	link.efficiency = 0.95;
	link.most = most;
	link.engaged = 1.0;
	id = lrg_drive_train_add_link (train, &link, &error);
	g_assert_no_error (error);
	return id;
}

/* A workshop: a motor on a gear, a belt that slips when it starts, a clutch to a
 * flywheel, and a differential with a fan on one side. */
static void
test_workshop (void)
{
	g_autoptr(LrgDriveTrain) train = lrg_drive_train_new ();
	g_autoptr(GChecksum)     sum = g_checksum_new (G_CHECKSUM_SHA256);
	g_autoptr(GError)        error = NULL;
	LrgDriveMotor            motor = { 0 };
	LrgDriveReading          now;
	guint                    shafts[6];
	guint                    clutch;
	guint                    belt;
	guint                    engine;
	guint                    slipped = 0;
	guint                    step;

	shafts[0] = shaft_of (train, 0.02, 0.05, 0.0);
	shafts[1] = shaft_of (train, 0.1, 0.1, 0.0);
	shafts[2] = shaft_of (train, 0.5, 0.2, 5.0);
	shafts[3] = shaft_of (train, 4.0, 0.1, 0.0);
	shafts[4] = shaft_of (train, 0.2, 0.1, 8.0);
	shafts[5] = shaft_of (train, 0.2, 0.3, 0.0);
	(void) link_of (train, LRG_DRIVE_LINK_GEAR, shafts[0], shafts[1], 0, -0.4, 0.0);
	belt = link_of (train, LRG_DRIVE_LINK_BELT, shafts[1], shafts[2], 0, 0.7, 12.0);
	clutch = link_of (train, LRG_DRIVE_LINK_CLUTCH, shafts[2], shafts[3], 0, 1.0, 20.0);
	(void) link_of (train, LRG_DRIVE_LINK_DIFFERENTIAL, shafts[3], shafts[4], shafts[5], 1.0, 0.0);
	motor.shaft = shafts[0];
	motor.volts_by_speed = 0.8;
	motor.ohms = 1.5;
	engine = lrg_drive_train_add_motor (train, &motor, &error);
	g_assert_no_error (error);
	for (step = 0; step < 3600; step++)
	{
		if (step % 600 == 0)
			g_assert_true (lrg_drive_train_set_supply (train, engine, step % 1200 == 0 ? 230.0 : 60.0, 0.25));
		if (step % 450 == 200)
			g_assert_true (lrg_drive_train_set_engaged (train, clutch, step % 900 == 200 ? 0.0 : 0.6));
		(void) lrg_drive_train_step (train, DT);
		add_to (sum, LRG_SIM_STATEFUL (train));
		g_assert_true (lrg_drive_train_read (train, belt, &now));
		slipped += now.slips;
	}
	g_assert_true (lrg_drive_train_read (train, shafts[4], &now));
	g_test_message ("the belt slipped in %u steps; the fan turned %.1f rad", slipped, now.turned);
	g_assert_cmpuint (slipped, >, 0);
	g_assert_cmpfloat (now.turned, !=, 0.0);
	hold ("workshop", g_checksum_get_string (sum), "219d650d8bab1976c81dfaf815e129e5412838500afc7eaa969f5e46ebab316a");
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/electric-golden/house", test_house);
	g_test_add_func ("/electric-golden/workshop", test_workshop);
	return g_test_run ();
}
