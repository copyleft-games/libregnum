/* test-air-types.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the parts of the air and of liquids have in common: values that can be
 * copied, words for numbers, properties that a level can hold, and that no
 * number a level or a script gives them ends a game.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* ==========================================================================
 * Values
 * ========================================================================== */

typedef gpointer (*CopyFunc) (gconstpointer value);
typedef void     (*FreeFunc) (gpointer value);

typedef struct
{
	const gchar *name;
	GType      (*type) (void);
	CopyFunc     copy;
	FreeFunc     free;
	gsize        size;
} Value;

#define VALUE(Type, type, copy, free) { #Type, type, (CopyFunc) copy, (FreeFunc) free, sizeof (Type) }

static const Value values[] = {
	VALUE (LrgAirCell, lrg_air_cell_get_type, lrg_air_cell_copy, lrg_air_cell_free),
	VALUE (LrgAirRoom, lrg_air_room_get_type, lrg_air_room_copy, lrg_air_room_free),
	VALUE (LrgAirOpening, lrg_air_opening_get_type, lrg_air_opening_copy, lrg_air_opening_free),
	VALUE (LrgAirWall, lrg_air_wall_get_type, lrg_air_wall_copy, lrg_air_wall_free),
	VALUE (LrgAirHit, lrg_air_hit_get_type, lrg_air_hit_copy, lrg_air_hit_free),
	VALUE (LrgAirSample, lrg_air_sample_get_type, lrg_air_sample_copy, lrg_air_sample_free),
	VALUE (LrgAirPath, lrg_air_path_get_type, lrg_air_path_copy, lrg_air_path_free),
	VALUE (LrgAirEcho, lrg_air_echo_get_type, lrg_air_echo_copy, lrg_air_echo_free),
	VALUE (LrgBlastWave, lrg_blast_wave_get_type, lrg_blast_wave_copy, lrg_blast_wave_free),
	VALUE (LrgImpact, lrg_impact_get_type, lrg_impact_copy, lrg_impact_free),
	VALUE (LrgShotCrack, lrg_shot_crack_get_type, lrg_shot_crack_copy, lrg_shot_crack_free),
	VALUE (LrgLiquid, lrg_liquid_get_type, lrg_liquid_copy, lrg_liquid_free),
	VALUE (LrgLiquidHearing, lrg_liquid_hearing_get_type, lrg_liquid_hearing_copy, lrg_liquid_hearing_free),
	VALUE (LrgLiquidSample, lrg_liquid_sample_get_type, lrg_liquid_sample_copy, lrg_liquid_sample_free),
	VALUE (LrgLiquidFall, lrg_liquid_fall_get_type, lrg_liquid_fall_copy, lrg_liquid_fall_free),
	VALUE (LrgLiquidSubmerged, lrg_liquid_submerged_get_type, lrg_liquid_submerged_copy, lrg_liquid_submerged_free),
	VALUE (LrgBuoyancyState, lrg_buoyancy_state_get_type, lrg_buoyancy_state_copy, lrg_buoyancy_state_free),
	VALUE (LrgLiquidSplash, lrg_liquid_splash_get_type, lrg_liquid_splash_copy, lrg_liquid_splash_free),
	VALUE (LrgAirBreath, lrg_air_breath_get_type, lrg_air_breath_copy, lrg_air_breath_free),
	VALUE (LrgVolatility, lrg_volatility_get_type, lrg_volatility_copy, lrg_volatility_free),
	VALUE (LrgHullMaterial, lrg_hull_material_get_type, lrg_hull_material_copy, lrg_hull_material_free),
	VALUE (LrgHullWall, lrg_hull_wall_get_type, lrg_hull_wall_copy, lrg_hull_wall_free),
	VALUE (LrgHullStrength, lrg_hull_strength_get_type, lrg_hull_strength_copy, lrg_hull_strength_free),
	VALUE (LrgHullEvent, lrg_hull_event_get_type, lrg_hull_event_copy, lrg_hull_event_free),
	VALUE (LrgHullRoomState, lrg_hull_room_state_get_type, lrg_hull_room_state_copy, lrg_hull_room_state_free),
	VALUE (LrgHullPartState, lrg_hull_part_state_get_type, lrg_hull_part_state_copy, lrg_hull_part_state_free),
	VALUE (LrgHullJet, lrg_hull_jet_get_type, lrg_hull_jet_copy, lrg_hull_jet_free),
	VALUE (LrgImplosion, lrg_implosion_get_type, lrg_implosion_copy, lrg_implosion_free),
	VALUE (LrgSeaState, lrg_sea_state_get_type, lrg_sea_state_copy, lrg_sea_state_free),
	VALUE (LrgShipGauges, lrg_ship_gauges_get_type, lrg_ship_gauges_copy, lrg_ship_gauges_free),
	VALUE (LrgLiquidFloater, lrg_liquid_floater_get_type, lrg_liquid_floater_copy, lrg_liquid_floater_free),
	VALUE (LrgLiquidLoad, lrg_liquid_load_get_type, lrg_liquid_load_copy, lrg_liquid_load_free),
	VALUE (LrgLiquidMatter, lrg_liquid_matter_get_type, lrg_liquid_matter_copy, lrg_liquid_matter_free),
	VALUE (LrgLiquidTotals, lrg_liquid_totals_get_type, lrg_liquid_totals_copy, lrg_liquid_totals_free),
	VALUE (LrgSeaPoint, lrg_sea_point_get_type, lrg_sea_point_copy, lrg_sea_point_free),
	VALUE (LrgSwimmerState, lrg_swimmer_state_get_type, lrg_swimmer_state_copy, lrg_swimmer_state_free)
};

static void
test_values (void)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (values); i++)
	{
		const Value       *v = &values[i];
		g_autofree guint8 *first = g_malloc (v->size);
		gpointer           second;
		gpointer           third;
		gsize              k;

		for (k = 0; k < v->size; k++)
			first[k] = (guint8) (k * 7u + i);
		g_assert_cmpstr (g_type_name (v->type ()), ==, v->name);
		g_assert_true (G_TYPE_IS_BOXED (v->type ()));
		second = v->copy (first);
		third = g_boxed_copy (v->type (), second);
		g_assert_true (second != (gpointer) first && third != second);
		g_assert_cmpmem (second, v->size, first, v->size);
		v->free (second);
		g_assert_cmpmem (third, v->size, first, v->size);
		g_boxed_free (v->type (), third);
		/* nothing gives nothing */
		g_assert_null (v->copy (NULL));
		v->free (NULL);
	}
}

/* These own their texts. */
static void
test_values_with_text (void)
{
	gchar          guid[] = "a guid";
	gchar          text[] = "a text";
	LrgAirFinding  finding;
	LrgAirFinding *finding2;
	LrgAirGuess    guess;
	LrgAirGuess   *guess2;

	memset (&finding, 0, sizeof finding);
	finding.kind = LRG_AIR_FINDING_BARE;
	finding.guid = guid;
	finding.text = text;
	finding2 = g_boxed_copy (LRG_TYPE_AIR_FINDING, &finding);
	g_assert_true (finding2->guid != guid && finding2->text != text);
	g_assert_cmpstr (finding2->guid, ==, guid);
	g_assert_cmpstr (finding2->text, ==, text);
	g_assert_cmpint (finding2->kind, ==, LRG_AIR_FINDING_BARE);
	lrg_air_finding_free (finding2);
	finding2 = lrg_air_finding_copy (&finding);
	g_boxed_free (LRG_TYPE_AIR_FINDING, finding2);
	lrg_air_finding_free (NULL);

	memset (&guess, 0, sizeof guess);
	guess.kind = LRG_AIR_GUESS_NAME;
	guess.guid = guid;
	guess.name = text;
	guess2 = g_boxed_copy (LRG_TYPE_AIR_GUESS, &guess);
	g_assert_true (guess2->guid != guid && guess2->name != text);
	g_assert_cmpstr (guess2->name, ==, text);
	g_assert_null (guess2->material);
	lrg_air_guess_free (guess2);
	guess2 = lrg_air_guess_copy (&guess);
	g_boxed_free (LRG_TYPE_AIR_GUESS, guess2);
	lrg_air_guess_free (NULL);

	/* and these are counted */
	g_assert_true (G_TYPE_IS_BOXED (LRG_TYPE_AIR_SNAPSHOT));
	g_assert_true (G_TYPE_IS_BOXED (LRG_TYPE_AIR_STATE));
	g_assert_true (G_TYPE_IS_BOXED (LRG_TYPE_AIR_PULSE));
	g_assert_cmpstr (g_quark_to_string (lrg_gpu_compute_error_quark ()), ==, "lrg-gpu-compute-error-quark");
}

/* What does not change is not copied but counted. */
static void
test_counted (void)
{
	LrgSeaColumn *sea = lrg_sea_column_new (35.0, 20.0, 3.0, 300.0, 101325.0, 9.81);
	LrgSeaColumn *second = lrg_sea_column_ref (sea);
	LrgSeaState   before;
	LrgSeaState   after;

	g_assert_true (second == sea);
	g_assert_true (G_TYPE_IS_BOXED (LRG_TYPE_SEA_COLUMN));
	lrg_sea_column_sample (sea, 100.0, &before);
	lrg_sea_column_unref (sea);
	/* the second still has it, and so does a value */
	sea = g_boxed_copy (LRG_TYPE_SEA_COLUMN, second);
	g_assert_true (sea == second);
	lrg_sea_column_unref (second);
	lrg_sea_column_sample (sea, 100.0, &after);
	g_assert_cmpfloat (after.pressure, >, 1e6);
	g_assert_cmpfloat (after.pressure, ==, before.pressure);
	g_boxed_free (LRG_TYPE_SEA_COLUMN, sea);
}

/* Levels and scripts say these by their nicks: each has one of its own, in small
 * letters with dashes. */
static void
test_words (void)
{
	GType (*const types[]) (void) = {
		lrg_air_backend_get_type, lrg_air_finding_kind_get_type, lrg_air_guess_kind_get_type, lrg_air_microphone_kind_get_type,
		lrg_air_pulse_kind_get_type, lrg_air_quality_get_type, lrg_air_quantity_get_type, lrg_air_species_get_type,
		lrg_air_vent_kind_get_type, lrg_blast_burst_get_type, lrg_impact_body_get_type, lrg_impact_material_get_type,
		lrg_gpu_texel_format_get_type, lrg_gpu_compute_error_get_type
	};
	GType (*const flags[]) (void) = { lrg_air_sides_get_type, lrg_air_debug_get_type, lrg_gpu_barrier_get_type };
	guint i;
	guint k;
	guint j;

	for (i = 0; i < G_N_ELEMENTS (types); i++)
	{
		GEnumClass *klass = g_type_class_ref (types[i] ());

		g_assert_true (G_IS_ENUM_CLASS (klass));
		g_assert_cmpuint (klass->n_values, >, 1);
		for (k = 0; k < klass->n_values; k++)
		{
			const GEnumValue *v = &klass->values[k];

			g_assert_true (g_enum_get_value_by_nick (klass, v->value_nick) == v);
			g_assert_true (g_enum_get_value (klass, v->value) == v);
			g_assert_true (g_str_has_prefix (v->value_name, "LRG_"));
			for (j = 0; v->value_nick[j] != '\0'; j++)
				g_assert_true (g_ascii_islower (v->value_nick[j]) || g_ascii_isdigit (v->value_nick[j]) || v->value_nick[j] == '-');
		}
		g_type_class_unref (klass);
	}
	for (i = 0; i < G_N_ELEMENTS (flags); i++)
	{
		GFlagsClass *klass = g_type_class_ref (flags[i] ());

		g_assert_true (G_IS_FLAGS_CLASS (klass));
		for (k = 0; k < klass->n_values; k++)
			g_assert_true (g_flags_get_value_by_nick (klass, klass->values[k].value_nick) == &klass->values[k]);
		g_type_class_unref (klass);
	}
}

/* ==========================================================================
 * Properties
 * ========================================================================== */

static const gchar *const parts[] = {
	"air-surface3d", "air3d", "air-sound3d", "air-contacts3d", "air-gun3d", "air-charge3d", "air-flow3d", "air-follow3d", "air-smoke3d",
	"air-pane3d", "air-vent3d", "air-tank3d", "air-source3d", "liquid3d", "liquid-source3d", "liquid-particles3d", "liquid-bubbles3d",
	"bond3d", "vessel3d", "pipe3d", "hatch3d", "dew3d", "bond-source3d", "sea-column3d", "ship3d", "hull3d", "hull-room3d", "hull-part3d",
	"hull-mount3d", "ocean3d", "raft3d", "raft-part3d", "swimmer3d", "ageing3d", "fire3d",
	"electric3d", "power-source3d", "battery3d", "switch3d", "breaker3d", "socket3d", "transformer3d", "circuit3d", "wire3d", "appliance3d",
	"machine3d", "shaft3d", "gearbox3d", "winch3d", "motor3d", "generator3d",
	"motor-vehicle3d", "drive-surface3d", "vehicle-sound3d", "machine-sound3d", "tire-marks3d", "tire-smoke3d", "car-exhaust3d", "car-leaks3d", "brake-glow3d"
};

static GType
type_of (const gchar *part)
{
	GType type = lrg_registry_lookup (lrg_engine_get_registry (lrg_engine_get_default ()), part);

	g_assert_true (g_type_is_a (type, LRG_TYPE_COMPONENT));
	return type;
}

/* A file is named by a property that ends in -path, as everywhere; what a new
 * part has is what its properties say they begin with, or an editor that leaves
 * such values out of a level would write another part than it shows. */
static void
test_properties (void)
{
	guint i;
	guint k;

	for (i = 0; i < G_N_ELEMENTS (parts); i++)
	{
		g_autoptr(GObject)      part = g_object_new (type_of (parts[i]), NULL);
		g_autofree GParamSpec **specs = NULL;
		guint                   n = 0;

		specs = g_object_class_list_properties (G_OBJECT_GET_CLASS (part), &n);
		for (k = 0; k < n; k++)
		{
			GParamSpec  *p = specs[k];
			const gchar *blurb = g_param_spec_get_blurb (p);
			GValue       value = G_VALUE_INIT;

			if (p->owner_type != G_OBJECT_TYPE (part) || !(p->flags & G_PARAM_READABLE))
				continue;
			g_assert_true (blurb != NULL && *blurb != '\0');
			if (G_IS_PARAM_SPEC_STRING (p) && (strstr (blurb, "file") != NULL || strstr (blurb, "(.") != NULL))
				g_assert_true (g_str_has_suffix (p->name, "-path"));
			g_assert_cmpstr (p->name, !=, "file");
			g_value_init (&value, p->value_type);
			g_object_get_property (part, p->name, &value);
			if ((p->flags & G_PARAM_WRITABLE) && !G_IS_PARAM_SPEC_OBJECT (p) && !G_IS_PARAM_SPEC_BOXED (p)
			    && !g_param_value_defaults (p, &value))
				g_error ("%s: %s does not begin with what it says", parts[i], p->name);
			g_value_unset (&value);
		}
	}
}

/* A small house with one of everything in it. */
static const gchar *const house =
	"type: level\nname: house\ndefault_view: 3d\nnodes:\n"
	"  - name: Floor\n    transform: {location: [2, -0.25, 2]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 5, size_y: 0.5, size_z: 5}}\n"
	"  - name: Ceiling\n    transform: {location: [2, 2.75, 2]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 5, size_y: 0.5, size_z: 5}}\n"
	"  - name: W\n    transform: {location: [-0.25, 1.25, 2]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 0.5, size_y: 2.5, size_z: 5}}\n"
	"  - name: E\n    transform: {location: [4.25, 1.25, 2]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 0.5, size_y: 2.5, size_z: 5}}\n"
	"  - name: N\n    transform: {location: [2, 1.25, -0.25]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 4, size_y: 2.5, size_z: 0.5}}\n"
	"  - name: Air\n    transform: {location: [2, -0.5, 2]}\n"
	"    components: [{type: air3d, props: {quality: low, size-x: 8, size-y: 4, size-z: 8, sound: false, background: false, wind-speed: 3}}]\n"
	"  - name: Ball\n    transform: {location: [1, 1, 1]}\n"
	"    physics: {body: dynamic, mass: 0.1, shapes: [{kind: sphere, radius: 0.1}]}\n"
	"  - name: Part\n    transform: {location: [2, 1, 2]}\n";

static LrgWorld3D *
make_house (void)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (serializer, house, -1, &error);
	LrgWorld3D                   *world = lrg_world3d_new ();

	g_assert_no_error (error);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	g_assert_no_error (error);
	return world;
}

static void
assert_sane (LrgWorld3D  *world,
             const gchar *part,
             const gchar *property,
             gdouble      number)
{
	static const gfloat  at[2][3] = { { 1.0f, 1.0f, 3.0f }, { 2.0f, 1.5f, 6.0f } };
	LrgAirFlowComponent *flow = lrg_air_flow_component_find (world);
	guint                i;
	guint                k;

	for (i = 0; flow != NULL && lrg_air_flow_component_get_flow (flow) != NULL && i < 2; i++)
	{
		LrgAirSample air;
		gboolean     sane;

		(void) lrg_air_flow_sample (lrg_air_flow_component_get_flow (flow), at[i], &air);
		sane = isfinite (air.pressure) && isfinite (air.temperature) && isfinite (air.density) && air.pressure >= 0.0 && air.temperature >= 0.0f;
		for (k = 0; k < 3; k++)
			sane = sane && isfinite (air.velocity[k]);
		if (!sane)
			g_error ("%s: %s = %g: the air is %g Pa, %g K and goes with %g %g %g", part, property, number, (gdouble) air.pressure,
			         (gdouble) air.temperature, (gdouble) air.velocity[0], (gdouble) air.velocity[1], (gdouble) air.velocity[2]);
	}
	{
		gfloat p[3];

		lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "Ball"), p);
		if (!isfinite (p[0]) || !isfinite (p[1]) || !isfinite (p[2]))
			g_error ("%s: %s = %g: a ball is lost", part, property, number);
	}
}

/* Warnings are right here, ends are not. */
static gboolean
only_the_worst (const gchar   *domain,
                GLogLevelFlags level,
                const gchar   *message,
                gpointer       user_data)
{
	(void) domain;
	(void) message;
	(void) user_data;
	return (level & (G_LOG_LEVEL_ERROR | G_LOG_FLAG_FATAL)) == (G_LOG_LEVEL_ERROR | G_LOG_FLAG_FATAL) && (level & G_LOG_LEVEL_ERROR) != 0;
}

/* Every number of a part, while it runs, is the least and the most it may be,
 * nothing, and tiny.  GObject refuses the others, and what is no number. */
static void
test_nonsense (gconstpointer data)
{
	const gchar            *part = data;
	g_autoptr(LrgWorld3D)   world = make_house ();
	LrgEntity3D            *entity = lrg_world3d_find_by_name (world, "Part");
	g_autoptr(LrgComponent) made = g_object_new (type_of (part), NULL);
	LrgComponent           *component = made;
	g_autofree GParamSpec **specs = NULL;
	guint                   n = 0;
	guint                   tried = 0;
	guint                   i;
	guint                   k;
	guint                   f;

	g_test_log_set_fatal_handler (only_the_worst, NULL);
	if (g_str_equal (part, "hull3d"))
	{
		/* a hull is its rooms */
		g_autoptr(LrgEntity3D)  below = lrg_entity3d_new_with_name ("Cabin");
		g_autoptr(LrgComponent) room = g_object_new (LRG_TYPE_HULL_ROOM_COMPONENT, NULL);

		lrg_entity3d_add_component (below, room);
		lrg_entity3d_add_child (entity, below);
	}
	lrg_entity3d_add_component (entity, component);
	if (g_str_equal (part, "air3d"))
	{
		/* the one that runs is the level's */
		(void) lrg_entity3d_remove_component (entity, component);
		component = LRG_COMPONENT (lrg_air_component_find (world));
	}
	if (component == NULL)
		g_error ("no %s", part);
	specs = g_object_class_list_properties (G_OBJECT_GET_CLASS (component), &n);
	for (f = 0; f < 5; f++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	for (k = 0; k < n; k++)
	{
		GParamSpec *p = specs[k];
		GValue      before = G_VALUE_INIT;
		gdouble     numbers[4];
		gdouble     least;
		gdouble     most;

		if (p->owner_type != type_of (part) || (p->flags & G_PARAM_READWRITE) != G_PARAM_READWRITE
		    || (p->flags & G_PARAM_CONSTRUCT_ONLY)
		    || (p->value_type != G_TYPE_FLOAT && p->value_type != G_TYPE_DOUBLE))
			continue;
		/* boxes of kilometres are for test-air-extreme */
		if (g_str_has_prefix (p->name, "size-") || g_str_has_prefix (p->name, "smoke-size-") || g_str_equal (p->name, "cell"))
			continue;
		g_value_init (&before, p->value_type);
		g_object_get_property (G_OBJECT (component), p->name, &before);
		if (p->value_type == G_TYPE_FLOAT)
		{
			least = (gdouble) G_PARAM_SPEC_FLOAT (p)->minimum;
			most = (gdouble) G_PARAM_SPEC_FLOAT (p)->maximum;
		}
		else
		{
			least = G_PARAM_SPEC_DOUBLE (p)->minimum;
			most = G_PARAM_SPEC_DOUBLE (p)->maximum;
		}
		numbers[0] = least;
		numbers[1] = most;
		numbers[2] = CLAMP (0.0, least, most);
		numbers[3] = CLAMP (1e-30, least, most);
		for (i = 0; i < G_N_ELEMENTS (numbers); i++)
		{
			GValue v = G_VALUE_INIT;

			g_value_init (&v, p->value_type);
			if (p->value_type == G_TYPE_FLOAT)
				g_value_set_float (&v, (gfloat) numbers[i]);
			else
				g_value_set_double (&v, numbers[i]);
			g_object_set_property (G_OBJECT (component), p->name, &v);
			g_value_unset (&v);
			for (f = 0; f < 3; f++)
				lrg_world3d_step (world, 1.0f / 60.0f);
			assert_sane (world, part, p->name, numbers[i]);
			tried++;
		}
		/* what was wrong is over when the number is right again */
		g_object_set_property (G_OBJECT (component), p->name, &before);
		g_value_unset (&before);
		for (f = 0; f < 3; f++)
			lrg_world3d_step (world, 1.0f / 60.0f);
	}
	assert_sane (world, part, "all", 0.0);
	g_test_message ("%u numbers", tried);
}

/* A word in a level that stands for nothing is told, with what counts instead. */
static void
test_unknown_words (void)
{
	g_autoptr(LrgWorld3D)            world = make_house ();
	g_autoptr(LrgEntity3D)           entity = lrg_entity3d_new_with_name ("Bomb");
	g_autoptr(LrgAirChargeComponent) charge = lrg_air_charge_component_new (0.01, "firecracker");
	g_autoptr(LrgComponent)          spray = g_object_new (type_of ("liquid-particles3d"), "liquid", "lemonade", "size-x", 0.4f, "size-y", 0.4f,
	                                                       "size-z", 0.4f, NULL);
	const gfloat                     at[3] = { 2.0f, 1.0f, 2.0f };

	lrg_entity3d_set_position (entity, at);
	lrg_world3d_add_entity (world, entity);
	lrg_world3d_step (world, 1.0f / 60.0f);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (charge));
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*firecracker*TNT*");
	g_assert_true (lrg_air_charge_component_detonate (charge, 0.0));
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_test_assert_expected_messages ();
	lrg_entity3d_add_component (lrg_world3d_find_by_name (world, "Part"), spray);
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*lemonade*water*");
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_test_assert_expected_messages ();
}

int
main (int    argc,
      char **argv)
{
	guint i;

	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_test_add_func ("/air-types/values", test_values);
	g_test_add_func ("/air-types/values-with-text", test_values_with_text);
	g_test_add_func ("/air-types/counted", test_counted);
	g_test_add_func ("/air-types/words", test_words);
	g_test_add_func ("/air-types/properties", test_properties);
	g_test_add_func ("/air-types/unknown-words", test_unknown_words);
	for (i = 0; i < G_N_ELEMENTS (parts); i++)
	{
		g_autofree gchar *path = g_strdup_printf ("/air-types/nonsense/%s", parts[i]);

		g_test_add_data_func (path, parts[i], test_nonsense);
	}
	return g_test_run ();
}
