/* lrg-anatomy.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <yaml-glib.h>

#include "../animation/lrg-rig-private.h"
#include "../graphics/lrg-terrain-asset-private.h"
#include "lrg-anatomy.h"
#include "lrg-substance-library.h"
#include "lrg-wound-private.h"
#include "lrg-wound-settings-private.h"

#define STEP      (5e-4)     /* m between two looks on the way through a body */

G_DEFINE_QUARK (lrg-anatomy-error-quark, lrg_anatomy_error)

/*
 * The body of the engine, over the rest pose of examples/data/photoreal-game/people/
 * person.rig.yaml: a person of 1.76 m who looks along +x, left is -z.  Outlines are
 * guesses by eye within the usual girths; vessels and organs lie where any atlas of
 * anatomy has them, some millimetres off.
 */
static const gchar default_data[] =
	"version: 1\n"
	"name: adult\n"
	"height: 1.76\n"
	"mass: 75\n"
	"mirror: true                       # every .L is there once more as .R, with -z\n"
	"# the bones of the rig this was drawn over: joint and far end\n"
	"joints:\n"
	"  hips: [-0.010, 0.960, 0, -0.010, 1.060, 0]\n"
	"  spine: [-0.012, 1.070, 0, -0.015, 1.200, 0]\n"
	"  chest: [-0.015, 1.210, 0, -0.022, 1.400, 0]\n"
	"  neck: [-0.034, 1.455, 0, -0.018, 1.540, 0]\n"
	"  head: [-0.018, 1.555, 0, -0.005, 1.680, 0]\n"
	"  clavicle.L: [-0.015, 1.410, -0.030, -0.022, 1.420, -0.150]\n"
	"  upper_arm.L: [-0.022, 1.405, -0.180, -0.022, 1.179, -0.338]\n"
	"  lower_arm.L: [-0.022, 1.175, -0.341, -0.008, 1.082, -0.406]\n"
	"  hand.L: [0.006, 0.985, -0.474, 0.012, 0.920, -0.519]\n"
	"  upper_leg.L: [-0.005, 0.915, -0.092, 0.002, 0.520, -0.100]\n"
	"  lower_leg.L: [0.002, 0.500, -0.100, -0.022, 0.140, -0.103]\n"
	"  foot.L: [-0.028, 0.085, -0.104, 0.065, 0.035, -0.110]\n"
	"# radii at both ends; flat: depth by width; skin and fat: m\n"
	"regions:\n"
	"  - {name: head, bone: head, from: [0.000, 1.570, 0], to: [-0.010, 1.665, 0], radii: [0.070, 0.090], skin: 0.004, fat: 0.002, trunk: true}\n"
	"  - {name: neck, bone: neck, from: [-0.034, 1.450, 0], to: [-0.018, 1.550, 0], radii: [0.062, 0.058], skin: 0.0015, fat: 0.004}\n"
	"  - {name: shoulder.L, bone: clavicle.L, from: [-0.020, 1.405, -0.060], to: [-0.022, 1.395, -0.165], radii: [0.055, 0.056], skin: 0.002, fat: 0.006}\n"
	"  - {name: chest, bone: chest, from: [-0.012, 1.215, 0], to: [-0.020, 1.335, 0], radii: [0.160, 0.160], flat: 0.72, skin: 0.002, fat: 0.008, trunk: true, ribs: [0.022, 0.007, 0.024, 0.013]}\n"
	"  - {name: belly, bone: spine, from: [-0.002, 1.050, 0], to: [-0.008, 1.170, 0], radii: [0.148, 0.150], flat: 0.72, skin: 0.002, fat: 0.015, trunk: true}\n"
	"  - {name: hip, bone: hips, from: [-0.010, 0.930, 0], to: [-0.010, 1.000, 0], radii: [0.160, 0.155], flat: 0.70, skin: 0.002, fat: 0.018, trunk: true}\n"
	"  - {name: upper-arm.L, bone: upper_arm.L, from: [-0.022, 1.385, -0.194], to: [-0.022, 1.185, -0.334], radii: [0.050, 0.042], skin: 0.0018, fat: 0.005}\n"
	"  - {name: forearm.L, bone: lower_arm.L, from: [-0.022, 1.175, -0.341], to: [0.004, 1.000, -0.4635], radii: [0.043, 0.029], skin: 0.0015, fat: 0.003}\n"
	"  - {name: hand.L, bone: hand.L, from: [0.006, 0.975, -0.481], to: [0.014, 0.900, -0.532], radii: [0.024, 0.022], skin: 0.0015, fat: 0.001}\n"
	"  - {name: thigh.L, bone: upper_leg.L, from: [0.000, 0.860, -0.094], to: [0.002, 0.540, -0.100], radii: [0.086, 0.062], skin: 0.0018, fat: 0.009}\n"
	"  - {name: calf.L, bone: lower_leg.L, from: [-0.006, 0.480, -0.100], to: [-0.022, 0.130, -0.103], radii: [0.056, 0.038], skin: 0.0015, fat: 0.005}\n"
	"  - {name: foot.L, bone: foot.L, from: [-0.028, 0.060, -0.104], to: [0.090, 0.035, -0.111], radii: [0.036, 0.030], skin: 0.002, fat: 0.003}\n"
	"# shell: m of hard bone round the marrow\n"
	"bones:\n"
	"  - {name: humerus.L, bone: upper_arm.L, from: [-0.022, 1.395, -0.187], to: [-0.022, 1.182, -0.336], radii: [0.0115, 0.0115], shell: 0.0045}\n"
	"  - {name: ulna.L, bone: lower_arm.L, from: [-0.034, 1.175, -0.345], to: [-0.004, 0.996, -0.470], radii: [0.0075, 0.0060], shell: 0.003}\n"
	"  - {name: radius.L, bone: lower_arm.L, from: [-0.012, 1.165, -0.345], to: [0.016, 0.998, -0.462], radii: [0.0075, 0.0075], shell: 0.003}\n"
	"  - {name: femur.L, bone: upper_leg.L, from: [-0.005, 0.900, -0.100], to: [0.000, 0.535, -0.100], radii: [0.0145, 0.0145], shell: 0.0065}\n"
	"  - {name: tibia.L, bone: lower_leg.L, from: [0.012, 0.490, -0.096], to: [0.000, 0.120, -0.098], radii: [0.0135, 0.0125], shell: 0.005}\n"
	"  - {name: fibula.L, bone: lower_leg.L, from: [-0.016, 0.470, -0.130], to: [-0.026, 0.120, -0.128], radii: [0.0065, 0.0065], shell: 0.003}\n"
	"  - {name: pelvis, bone: hips, from: [-0.030, 0.985, -0.095], to: [-0.030, 0.985, 0.095], radii: [0.030, 0.030], shell: 0.004}\n"
	"  - {name: spine, bone: spine, from: [-0.062, 1.000, 0], to: [-0.068, 1.210, 0], radii: [0.021, 0.019], shell: 0.004}\n"
	"  - {name: spine of the chest, bone: chest, from: [-0.068, 1.210, 0], to: [-0.050, 1.440, 0], radii: [0.018, 0.014], shell: 0.004}\n"
	"  - {name: breastbone, bone: chest, from: [0.088, 1.215, 0], to: [0.078, 1.360, 0], radii: [0.010, 0.012], shell: 0.003}\n"
	"  - {name: spine of the neck, bone: neck, from: [-0.046, 1.440, 0], to: [-0.030, 1.550, 0], radii: [0.013, 0.013], shell: 0.004}\n"
	"  - {name: collarbone.L, bone: clavicle.L, from: [0.030, 1.412, -0.020], to: [0.000, 1.425, -0.160], radii: [0.0065, 0.0065], shell: 0.003}\n"
	"  - {name: skull, bone: head, from: [0.000, 1.600, 0], to: [-0.010, 1.662, 0], radii: [0.066, 0.083], shell: 0.0065}\n"
	"# large vessels, radius inside; brachial artery 4.35 mm (PMC6016218), common and\n"
	"# superficial femoral vein 10.5 and 6.6 mm wide (PubMed 9129422), the others by eye\n"
	"vessels:\n"
	"  - {name: aorta, kind: artery, bone: spine, from: [-0.036, 1.010, -0.006], to: [-0.040, 1.210, -0.010], radius: 0.0100}\n"
	"  - {name: aorta in the chest, kind: artery, bone: chest, from: [-0.040, 1.210, -0.010], to: [-0.030, 1.360, -0.014], radius: 0.0120}\n"
	"  - {name: vena cava, kind: vein, bone: spine, from: [-0.034, 1.010, 0.018], to: [-0.028, 1.230, 0.020], radius: 0.0100}\n"
	"  - {name: carotid artery.L, kind: artery, bone: neck, from: [-0.012, 1.440, -0.022], to: [-0.006, 1.550, -0.030], radius: 0.0031}\n"
	"  - {name: jugular vein.L, kind: vein, bone: neck, from: [-0.010, 1.440, -0.032], to: [-0.008, 1.550, -0.038], radius: 0.0050}\n"
	"  - {name: subclavian artery.L, kind: artery, bone: clavicle.L, from: [-0.004, 1.412, -0.030], to: [-0.012, 1.396, -0.150], radius: 0.0035}\n"
	"  - {name: brachial artery.L, kind: artery, bone: upper_arm.L, from: [-0.018, 1.386, -0.164], to: [-0.010, 1.176, -0.326], radius: 0.0022}\n"
	"  - {name: brachial vein.L, kind: vein, bone: upper_arm.L, from: [-0.026, 1.383, -0.162], to: [-0.018, 1.173, -0.322], radius: 0.0021}\n"
	"  - {name: radial artery.L, kind: artery, bone: lower_arm.L, from: [-0.004, 1.160, -0.336], to: [0.018, 0.995, -0.452], radius: 0.0012}\n"
	"  - {name: ulnar artery.L, kind: artery, bone: lower_arm.L, from: [-0.018, 1.158, -0.332], to: [0.002, 0.990, -0.456], radius: 0.0012}\n"
	"  - {name: iliac artery.L, kind: artery, bone: hips, from: [-0.034, 1.010, -0.010], to: [0.045, 0.905, -0.075], radius: 0.0040}\n"
	"  - {name: femoral artery.L, kind: artery, bone: upper_leg.L, from: [0.048, 0.890, -0.078], to: [-0.018, 0.560, -0.082], radius: 0.0032}\n"
	"  - {name: femoral vein.L, kind: vein, bone: upper_leg.L, from: [0.044, 0.890, -0.068], to: [-0.026, 0.560, -0.086], radius: 0.0034}\n"
	"  - {name: tibial artery.L, kind: artery, bone: lower_leg.L, from: [-0.022, 0.470, -0.102], to: [-0.024, 0.130, -0.090], radius: 0.0013}\n"
	"organs:\n"
	"  - {name: heart, kind: heart, bone: chest, at: [0.022, 1.255, -0.020], radii: [0.036, 0.058, 0.046]}\n"
	"  - {name: left lung, kind: lung, bone: chest, at: [-0.012, 1.280, -0.072], radii: [0.078, 0.125, 0.056]}\n"
	"  - {name: right lung, kind: lung, bone: chest, at: [-0.012, 1.285, 0.072], radii: [0.078, 0.120, 0.058]}\n"
	"  - {name: liver, kind: liver, bone: spine, at: [0.012, 1.150, 0.055], radii: [0.070, 0.050, 0.080]}\n"
	"  - {name: spleen, kind: liver, bone: spine, at: [-0.030, 1.150, -0.090], radii: [0.035, 0.045, 0.022]}\n"
	"  - {name: brain, kind: brain, bone: head, at: [-0.008, 1.655, 0], radii: [0.082, 0.062, 0.066]}\n";

/* ==========================================================================
 * Types
 * ========================================================================== */

#define DEFINE_ENUM(function, name, ...) \
GType \
function (void) \
{ \
	static gsize type = 0; \
\
	if (g_once_init_enter (&type)) \
	{ \
		static const GEnumValue values[] = { __VA_ARGS__, { 0, NULL, NULL } }; \
\
		g_once_init_leave (&type, g_enum_register_static (name, values)); \
	} \
	return (GType) type; \
}

DEFINE_ENUM (lrg_tissue_get_type, "LrgTissue",
             { LRG_TISSUE_NONE, "LRG_TISSUE_NONE", "none" }, { LRG_TISSUE_SKIN, "LRG_TISSUE_SKIN", "skin" },
             { LRG_TISSUE_FAT, "LRG_TISSUE_FAT", "fat" }, { LRG_TISSUE_MUSCLE, "LRG_TISSUE_MUSCLE", "muscle" },
             { LRG_TISSUE_BONE, "LRG_TISSUE_BONE", "bone" }, { LRG_TISSUE_ARTERY, "LRG_TISSUE_ARTERY", "artery" },
             { LRG_TISSUE_VEIN, "LRG_TISSUE_VEIN", "vein" }, { LRG_TISSUE_HEART, "LRG_TISSUE_HEART", "heart" },
             { LRG_TISSUE_LUNG, "LRG_TISSUE_LUNG", "lung" }, { LRG_TISSUE_LIVER, "LRG_TISSUE_LIVER", "liver" },
             { LRG_TISSUE_BRAIN, "LRG_TISSUE_BRAIN", "brain" })
DEFINE_ENUM (lrg_wound_outcome_get_type, "LrgWoundOutcome",
             { LRG_WOUND_OUTCOME_STOPPED, "LRG_WOUND_OUTCOME_STOPPED", "stopped" },
             { LRG_WOUND_OUTCOME_BRUISE, "LRG_WOUND_OUTCOME_BRUISE", "bruise" },
             { LRG_WOUND_OUTCOME_GRAZE, "LRG_WOUND_OUTCOME_GRAZE", "graze" },
             { LRG_WOUND_OUTCOME_LODGED, "LRG_WOUND_OUTCOME_LODGED", "lodged" },
             { LRG_WOUND_OUTCOME_THROUGH, "LRG_WOUND_OUTCOME_THROUGH", "through" },
             { LRG_WOUND_OUTCOME_CLOSED, "LRG_WOUND_OUTCOME_CLOSED", "closed" })

LrgWoundTrack *
lrg_wound_track_copy (const LrgWoundTrack *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_wound_track_free (LrgWoundTrack *self)
{
	g_free (self);
}

G_DEFINE_BOXED_TYPE (LrgWoundTrack, lrg_wound_track, lrg_wound_track_copy, lrg_wound_track_free)

gchar *
lrg_wound_track_describe (const LrgWoundTrack *self)
{
	GString *out;

	g_return_val_if_fail (self != NULL, NULL);

	out = g_string_new (self->region);
	switch (self->outcome)
	{
	case LRG_WOUND_OUTCOME_STOPPED:
		g_string_append_printf (out, ": stopped by what is worn, %.0f J, pressed in %.0f mm", self->energy_worn, 1e3 * self->dent);
		return g_string_free (out, FALSE);
	case LRG_WOUND_OUTCOME_BRUISE:
		g_string_append_printf (out, ": a bruise, %.0f m/s are too slow for skin", self->speed_skin);
		return g_string_free (out, FALSE);
	case LRG_WOUND_OUTCOME_CLOSED:
		g_string_append (out, self->bone_hit ? ": broken, under skin that held" : ": hurt inside, under skin that held");
		return g_string_free (out, FALSE);
	case LRG_WOUND_OUTCOME_GRAZE:
		if (!(self->speed_in > 0.0))
		{
			g_string_append_printf (out, ": the skin is split, %.0f mm", 1e3 * self->depth);
			return g_string_free (out, FALSE);
		}
		g_string_append_printf (out, ": a graze of %.0f mm", 1e3 * self->depth);
		break;
	case LRG_WOUND_OUTCOME_LODGED:
		g_string_append_printf (out, ": %.0f mm deep, and still in there", 1e3 * self->depth);
		break;
	case LRG_WOUND_OUTCOME_THROUGH:
	default:
		g_string_append_printf (out, ": through, %.0f mm, out at %.0f m/s", 1e3 * self->depth, self->speed_out);
		break;
	}
	g_string_append_printf (out, "; in at %.0f m/s, %.0f J given", self->speed_in, self->energy_body);
	if (self->bone_hit)
		g_string_append (out, "; bone");
	if (self->artery[0] != '\0')
		g_string_append_printf (out, "; %s", self->artery);
	if (self->vein[0] != '\0')
		g_string_append_printf (out, "; %s", self->vein);
	if (self->through[LRG_TISSUE_HEART] > 0.0)
		g_string_append (out, "; heart");
	if (self->through[LRG_TISSUE_LUNG] > 0.0)
		g_string_append (out, "; lung");
	if (self->through[LRG_TISSUE_LIVER] > 0.0)
		g_string_append (out, "; liver or spleen");
	return g_string_free (out, FALSE);
}

/* Every number of a track in a fixed order: to be written, or read. */
#define TRACK_NUMBERS (74)
/* the last ones, which a track has only where a bullet did not come nose first */
#define TRACK_LIES    (6)

static guint
track_numbers (LrgWoundTrack *t,
               gdouble       *v,
               gboolean       write)
{
	guint n = 0;
	guint k;

#define PASS(type, field) \
	G_STMT_START { \
		if (write) \
			t->field = (type) v[n]; \
		else \
			v[n] = (gdouble) t->field; \
		n++; \
	} G_STMT_END
/* a number of a file that a whole one cannot be is the nearest that it can */
#define WHOLE(type, field, low, high) \
	G_STMT_START { \
		if (write) \
			t->field = (type) CLAMP (v[n], (low), (high)); \
		else \
			v[n] = (gdouble) t->field; \
		n++; \
	} G_STMT_END
#define PASS3(field) for (k = 0; k < 3; k++) PASS (gfloat, field[k])

	WHOLE (LrgWoundOutcome, outcome, 0.0, (gdouble) LRG_WOUND_OUTCOME_CLOSED);
	WHOLE (gint, bone_in, -1.0, 65535.0);
	WHOLE (gint, bone_out, -1.0, 65535.0);
	PASS3 (entry);
	PASS3 (entry_rest);
	PASS3 (entry_normal);
	PASS3 (exit);
	PASS3 (exit_rest);
	PASS3 (exit_normal);
	PASS3 (direction);
	PASS (gdouble, speed_in);
	PASS (gdouble, speed_skin);
	PASS (gdouble, speed_out);
	PASS (gdouble, depth);
	for (k = 0; k < LRG_N_TISSUES; k++)
		PASS (gdouble, through[k]);
	PASS (gdouble, energy_worn);
	PASS (gdouble, energy_body);
	PASS (gdouble, energy_out);
	PASS (gdouble, hole_in);
	PASS (gdouble, hole_out);
	PASS (gdouble, yaw_out);
	PASS (gdouble, dent);
	WHOLE (guint, garments_in, 0.0, 65535.0);
	WHOLE (guint, garments_out, 0.0, 65535.0);
	WHOLE (gint, stopped_by, -1.0, 65535.0);
	WHOLE (gboolean, broke, 0.0, 1.0);
	WHOLE (gboolean, bone_hit, 0.0, 1.0);
	PASS (gdouble, artery_radius);
	PASS (gdouble, artery_opening);
	PASS (gdouble, vein_opening);
	PASS (gdouble, torn);
	PASS (gdouble, organ_torn);
	WHOLE (gboolean, trunk, 0.0, 1.0);
	PASS (gdouble, mass_out);
	PASS3 (lie_in);
	PASS3 (lie_out);
#undef WHOLE
#undef PASS3
#undef PASS
	return n;
}

GVariant *
_lrg_wound_track_to_variant (const LrgWoundTrack *track)
{
	LrgWoundTrack copy = *track;
	gdouble       v[TRACK_NUMBERS];
	guint         n = track_numbers (&copy, v, FALSE);
	guint         k;

	for (k = 0; k < TRACK_LIES && v[n - TRACK_LIES + k] == 0.0; k++)
		;
	if (k == TRACK_LIES)
		n -= TRACK_LIES;
	return g_variant_new ("(sss@ad)", track->region, track->artery, track->vein, g_variant_new_fixed_array (G_VARIANT_TYPE_DOUBLE, v, n, sizeof (gdouble)));
}

gboolean
_lrg_wound_track_from_variant (LrgWoundTrack *track,
                               GVariant      *variant)
{
	g_autoptr(GVariant) numbers = NULL;
	const gdouble      *v;
	gdouble             all[TRACK_NUMBERS];
	const gchar        *names[3];
	gsize               n = 0;
	gsize               i;

	memset (track, 0, sizeof *track);
	g_variant_get (variant, "(&s&s&s@ad)", &names[0], &names[1], &names[2], &numbers);
	v = g_variant_get_fixed_array (numbers, &n, sizeof (gdouble));
	{
		const guint whole = track_numbers (track, all, FALSE);

		if (n != whole && n != whole - TRACK_LIES)
			return FALSE;
	}
	for (i = 0; i < n; i++)
	{
		if (!isfinite (v[i]) || fabs (v[i]) > 1e9)
			return FALSE;
		all[i] = v[i];
	}
	if (all[0] < 0.0 || all[0] > LRG_WOUND_OUTCOME_CLOSED)
		return FALSE;
	(void) track_numbers (track, all, TRUE);
	g_strlcpy (track->region, names[0], sizeof track->region);
	g_strlcpy (track->artery, names[1], sizeof track->artery);
	g_strlcpy (track->vein, names[2], sizeof track->vein);
	return TRUE;
}

/* ==========================================================================
 * What is worn
 * ========================================================================== */

typedef struct
{
	gchar     *name;
	gchar     *part;
	gchar    **covers;
	LrgLayers *layers;
	gboolean   off;          /* it lies somewhere, and covers nothing */
	GArray    *hits;         /* gfloat[3], where ceramic in it broke, on the body at rest */
} Garment;

struct _LrgOutfit
{
	GObject    parent_instance;
	GPtrArray *garments;
};

G_DEFINE_FINAL_TYPE (LrgOutfit, lrg_outfit, G_TYPE_OBJECT)

static void
garment_free (gpointer data)
{
	Garment *garment = data;

	g_free (garment->name);
	g_free (garment->part);
	g_strfreev (garment->covers);
	g_clear_pointer (&garment->layers, lrg_layers_unref);
	g_clear_pointer (&garment->hits, g_array_unref);
	g_free (garment);
}

static void
lrg_outfit_finalize (GObject *object)
{
	g_ptr_array_unref (LRG_OUTFIT (object)->garments);
	G_OBJECT_CLASS (lrg_outfit_parent_class)->finalize (object);
}

static void
lrg_outfit_class_init (LrgOutfitClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_outfit_finalize;
}

static void
lrg_outfit_init (LrgOutfit *self)
{
	self->garments = g_ptr_array_new_with_free_func (garment_free);
}

LrgOutfit *
lrg_outfit_new (void)
{
	return g_object_new (LRG_TYPE_OUTFIT, NULL);
}

gint
lrg_outfit_add (LrgOutfit    *self,
                const gchar  *name,
                const gchar  *layers,
                const gchar  *covers,
                const gchar  *part,
                GError      **error)
{
	g_autoptr(LrgLayers) made = NULL;
	Garment             *garment;

	g_return_val_if_fail (LRG_IS_OUTFIT (self) && layers != NULL && covers != NULL, -1);

	made = lrg_layers_new_from_text (layers, error);
	if (made == NULL)
		return -1;
	if (!isfinite (lrg_layers_get_wall (made)) || lrg_layers_get_n (made) == 0)
	{
		g_set_error (error, LRG_ANATOMY_ERROR, LRG_ANATOMY_ERROR_PARSE, "\"%s\": every layer of what is worn needs a thickness", layers);
		return -1;
	}
	{
		/* what nobody knows would hold nothing, and nobody would see why */
		guint k;

		for (k = 0; k < lrg_layers_get_n (made); k++)
			if (lrg_layers_get_substance (made, k) == NULL)
			{
				g_set_error (error, LRG_ANATOMY_ERROR, LRG_ANATOMY_ERROR_PARSE, "there is no material \"%s\"", lrg_layers_get_name (made, k));
				return -1;
			}
	}
	garment = g_new0 (Garment, 1);
	garment->hits = g_array_new (FALSE, FALSE, sizeof (gfloat));
	garment->name = g_strdup (name != NULL ? name : "");
	garment->part = g_strdup (part);
	garment->covers = g_strsplit_set (covers, " ,\t\n", -1);
	garment->layers = g_steal_pointer (&made);
	g_ptr_array_add (self->garments, garment);
	return (gint) self->garments->len - 1;
}

static const Garment *
garment_at (LrgOutfit *self,
            guint      i)
{
	g_return_val_if_fail (LRG_IS_OUTFIT (self), NULL);
	return i < self->garments->len ? g_ptr_array_index (self->garments, i) : NULL;
}

guint
lrg_outfit_get_n (LrgOutfit *self)
{
	g_return_val_if_fail (LRG_IS_OUTFIT (self), 0);
	return self->garments->len;
}

/**
 * lrg_outfit_get_name:
 * @self: an #LrgOutfit
 * @garment: a number
 *
 * Returns: (transfer none) (nullable): what it is called
 *
 * Since: 0.38
 */
const gchar *
lrg_outfit_get_name (LrgOutfit *self,
                     guint      garment)
{
	const Garment *it = garment_at (self, garment);

	return it != NULL ? it->name : NULL;
}

/**
 * lrg_outfit_get_part:
 * @self: an #LrgOutfit
 * @garment: a number
 *
 * Returns: (transfer none) (nullable): the part of the person that shows it
 *
 * Since: 0.38
 */
const gchar *
lrg_outfit_get_part (LrgOutfit *self,
                     guint      garment)
{
	const Garment *it = garment_at (self, garment);

	return it != NULL ? it->part : NULL;
}

/**
 * lrg_outfit_get_layers:
 * @self: an #LrgOutfit
 * @garment: a number
 *
 * Returns: (transfer none) (nullable): what it is made of, from the outside in
 *
 * Since: 0.38
 */
LrgLayers *
lrg_outfit_get_layers (LrgOutfit *self,
                       guint      garment)
{
	const Garment *it = garment_at (self, garment);

	return it != NULL ? it->layers : NULL;
}

void
_lrg_outfit_set_worn (LrgOutfit *self,
                      guint      garment,
                      gboolean   worn)
{
	if (garment < self->garments->len)
		((Garment *) g_ptr_array_index (self->garments, garment))->off = !worn;
}

gboolean
lrg_outfit_covers (LrgOutfit   *self,
                   guint        garment,
                   const gchar *region)
{
	const Garment *it = garment_at (self, garment);
	guint          i;

	for (i = 0; it != NULL && !it->off && region != NULL && it->covers[i] != NULL; i++)
		if (*it->covers[i] != '\0' && g_pattern_match_simple (it->covers[i], region))
			return TRUE;
	return FALSE;
}

/* ==========================================================================
 * Volumes
 * ========================================================================== */

typedef enum { VOLUME_REGION, VOLUME_BONE, VOLUME_VESSEL, VOLUME_ORGAN } VolumeKind;

typedef struct
{
	VolumeKind kind;
	LrgTissue  tissue;
	gchar     *name;
	gchar     *bone;
	gint       at_bone;    /* of the rig; -1 without one */
	gfloat     from[3];    /* organs: the middle */
	gfloat     to[3];      /* organs: the radii */
	gfloat     radii[2];
	gfloat     flat;
	gfloat     skin;
	gfloat     fat;
	gfloat     shell;
	gfloat     ribs[4];    /* depth, thickness, spacing, height; no ribs: 0 */
	gboolean   trunk;
} Volume;

typedef struct
{
	gchar *name;
	gfloat ends[6];
} Joint;

struct _LrgAnatomy
{
	GObject    parent_instance;

	gfloat     height;
	gfloat     mass;
	GPtrArray *volumes;
	GPtrArray *joints;
	gboolean   fitted;
};

G_DEFINE_FINAL_TYPE (LrgAnatomy, lrg_anatomy, G_TYPE_OBJECT)

static void
volume_free (gpointer data)
{
	Volume *volume = data;

	g_free (volume->name);
	g_free (volume->bone);
	g_free (volume);
}

static void
joint_free (gpointer data)
{
	g_free (((Joint *) data)->name);
	g_free (data);
}

static void
lrg_anatomy_finalize (GObject *object)
{
	LrgAnatomy *self = LRG_ANATOMY (object);

	g_ptr_array_unref (self->volumes);
	g_ptr_array_unref (self->joints);
	G_OBJECT_CLASS (lrg_anatomy_parent_class)->finalize (object);
}

static void
lrg_anatomy_class_init (LrgAnatomyClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_anatomy_finalize;
}

static void
lrg_anatomy_init (LrgAnatomy *self)
{
	self->height = 1.76f;
	self->mass = 75.0f;
	self->volumes = g_ptr_array_new_with_free_func (volume_free);
	self->joints = g_ptr_array_new_with_free_func (joint_free);
}

static gfloat
dot (const gfloat *a,
     const gfloat *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* How far a place is outside of a volume, below 0 inside; and which way is out. */
static gfloat
outside (const Volume *volume,
         const gfloat *p,
         gfloat       *normal)
{
	gfloat axis[3];
	gfloat q[3];
	gfloat t = 0.0f;
	gfloat length2;
	gfloat r;
	gfloat far;
	gfloat slope;
	guint  k;

	if (volume->kind == VOLUME_ORGAN)
	{
		gfloat a = 0.0f;
		gfloat b = 0.0f;

		/* an ellipsoid: near enough by its slope */
		for (k = 0; k < 3; k++)
		{
			const gfloat u = (p[k] - volume->from[k]) / volume->to[k];

			a += u * u;
			b += u * u / (volume->to[k] * volume->to[k]);
		}
		a = sqrtf (a);
		return a > 1e-6f ? a * (a - 1.0f) / sqrtf (b) : -MIN (volume->to[0], MIN (volume->to[1], volume->to[2]));
	}
	for (k = 0; k < 3; k++)
	{
		axis[k] = volume->to[k] - volume->from[k];
		q[k] = p[k] - volume->from[k];
	}
	length2 = dot (axis, axis);
	if (length2 > 1e-12f)
		t = CLAMP (dot (q, axis) / length2, 0.0f, 1.0f);
	r = volume->radii[0] + t * (volume->radii[1] - volume->radii[0]);
	for (k = 0; k < 3; k++)
		q[k] -= t * axis[k];
	q[0] /= volume->flat;
	far = sqrtf (dot (q, q));
	if (far < 1e-6f)
	{
		if (normal != NULL)
		{
			normal[0] = 1.0f;
			normal[1] = normal[2] = 0.0f;
		}
		return -r * MIN (volume->flat, 1.0f);
	}
	q[0] /= volume->flat;
	slope = sqrtf (dot (q, q)) / far;
	if (normal != NULL)
		for (k = 0; k < 3; k++)
			normal[k] = q[k] / (far * slope);
	return (far - r) / slope;
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static gboolean
read_name (TerrainReader *rd,
           YamlNode      *node,
           const gchar   *path,
           gchar        **out)
{
	const gchar *text = NULL;

	if (!_lrg_terrain_rd_string (rd, node, path, &text))
		return FALSE;
	if (strlen (text) >= LRG_WOUND_NAME_SIZE)
		return _lrg_terrain_rd_fail (rd, path, "a name has at most %d letters", LRG_WOUND_NAME_SIZE - 1);
	g_free (*out);
	*out = g_strdup (text);
	return TRUE;
}

static gboolean
read_tissue (TerrainReader *rd,
             YamlNode      *node,
             const gchar   *path,
             Volume        *volume)
{
	const gchar *text = NULL;
	GEnumClass  *klass;
	GEnumValue  *value;

	if (!_lrg_terrain_rd_string (rd, node, path, &text))
		return FALSE;
	klass = g_type_class_ref (LRG_TYPE_TISSUE);
	value = g_enum_get_value_by_nick (klass, text);
	if (value != NULL)
		volume->tissue = (LrgTissue) value->value;
	g_type_class_unref (klass);
	if (value == NULL || (volume->kind == VOLUME_VESSEL) != (value->value == LRG_TISSUE_ARTERY || value->value == LRG_TISSUE_VEIN)
	    || value->value == LRG_TISSUE_NONE)
		return _lrg_terrain_rd_fail (rd, path, "\"%s\" is no kind of %s", text, volume->kind == VOLUME_VESSEL ? "vessel" : "organ");
	return TRUE;
}

static Volume *
read_volume (TerrainReader *rd,
             YamlNode      *node,
             const gchar   *path,
             VolumeKind     kind)
{
	Volume      *volume = g_new0 (Volume, 1);
	YamlMapping *map = NULL;
	gboolean     good = _lrg_terrain_rd_mapping (rd, node, path, &map);
	guint        i;

	volume->kind = kind;
	volume->at_bone = -1;
	volume->flat = 1.0f;
	volume->tissue = kind == VOLUME_REGION ? LRG_TISSUE_MUSCLE : kind == VOLUME_BONE ? LRG_TISSUE_BONE : LRG_TISSUE_NONE;
	for (i = 0; good && i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *member = yaml_mapping_get_value (map, i);
		g_autofree gchar *p = g_strdup_printf ("%s/%s", path, key);

		if (g_str_equal (key, "name"))
			good = read_name (rd, member, p, &volume->name);
		else if (g_str_equal (key, "bone"))
			good = read_name (rd, member, p, &volume->bone);
		else if (g_str_equal (key, "from") || (kind == VOLUME_ORGAN && g_str_equal (key, "at")))
			good = _lrg_terrain_rd_numbers (rd, member, p, 3, 3, volume->from, NULL);
		else if (g_str_equal (key, "to") || (kind == VOLUME_ORGAN && g_str_equal (key, "radii")))
			good = _lrg_terrain_rd_numbers (rd, member, p, 3, 3, volume->to, NULL);
		else if (g_str_equal (key, "radii"))
			good = _lrg_terrain_rd_numbers (rd, member, p, 2, 2, volume->radii, NULL);
		else if (g_str_equal (key, "radius"))
		{
			good = _lrg_terrain_rd_number (rd, member, p, 1e-5, 10.0, &volume->radii[0]);
			volume->radii[1] = volume->radii[0];
		}
		else if (g_str_equal (key, "flat") && kind == VOLUME_REGION)
			good = _lrg_terrain_rd_number (rd, member, p, 0.05, 20.0, &volume->flat);
		else if (g_str_equal (key, "skin") && kind == VOLUME_REGION)
			good = _lrg_terrain_rd_number (rd, member, p, 0.0, 1.0, &volume->skin);
		else if (g_str_equal (key, "fat") && kind == VOLUME_REGION)
			good = _lrg_terrain_rd_number (rd, member, p, 0.0, 1.0, &volume->fat);
		else if (g_str_equal (key, "shell") && kind == VOLUME_BONE)
			good = _lrg_terrain_rd_number (rd, member, p, 0.0, 1.0, &volume->shell);
		else if (g_str_equal (key, "ribs") && kind == VOLUME_REGION)
			good = _lrg_terrain_rd_numbers (rd, member, p, 4, 4, volume->ribs, NULL);
		else if (g_str_equal (key, "trunk") && kind == VOLUME_REGION)
			good = _lrg_terrain_rd_boolean (rd, member, p, &volume->trunk);
		else if (g_str_equal (key, "kind") && kind >= VOLUME_VESSEL)
			good = read_tissue (rd, member, p, volume);
		else
			good = _lrg_terrain_rd_fail (rd, p, "unknown key");
	}
	if (good && (volume->name == NULL || volume->bone == NULL || volume->tissue == LRG_TISSUE_NONE))
		good = _lrg_terrain_rd_fail (rd, path, "it needs a name, a bone%s", kind >= VOLUME_VESSEL ? " and a kind" : "");
	if (good && (kind == VOLUME_ORGAN ? !(volume->to[0] > 0.0f && volume->to[1] > 0.0f && volume->to[2] > 0.0f)
	                                  : !(volume->radii[0] > 0.0f && volume->radii[1] > 0.0f)))
		good = _lrg_terrain_rd_fail (rd, path, "its radii are more than 0");
	if (good && volume->ribs[1] > 0.0f && !(volume->ribs[2] > 0.0f))
		good = _lrg_terrain_rd_fail (rd, path, "ribs: depth, thickness, spacing, height");
	if (!good)
	{
		volume_free (volume);
		return NULL;
	}
	return volume;
}

static gboolean
read_joints (LrgAnatomy    *self,
             TerrainReader *rd,
             YamlNode      *node)
{
	YamlMapping *map;
	guint        i;

	if (!_lrg_terrain_rd_mapping (rd, node, "/joints", &map))
		return FALSE;
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		Joint            *joint = g_new0 (Joint, 1);
		g_autofree gchar *p = g_strdup_printf ("/joints/%s", yaml_mapping_get_key (map, i));

		joint->name = g_strdup (yaml_mapping_get_key (map, i));
		g_ptr_array_add (self->joints, joint);
		if (!_lrg_terrain_rd_numbers (rd, yaml_mapping_get_value (map, i), p, 6, 6, joint->ends, NULL))
			return FALSE;
	}
	return TRUE;
}

static gchar *
other_side (const gchar *name)
{
	return g_str_has_suffix (name, ".L") ? g_strdup_printf ("%.*s.R", (gint) strlen (name) - 2, name) : NULL;
}

static void
mirror (LrgAnatomy *self)
{
	const guint n = self->volumes->len;
	const guint m = self->joints->len;
	guint       i;

	for (i = 0; i < n; i++)
	{
		const Volume *volume = g_ptr_array_index (self->volumes, i);
		gchar        *name = other_side (volume->name);
		Volume       *other;

		if (name == NULL)
			continue;
		other = g_memdup2 (volume, sizeof *volume);
		other->name = name;
		other->bone = other_side (volume->bone);
		if (other->bone == NULL)
			other->bone = g_strdup (volume->bone);
		other->from[2] = -other->from[2];
		if (volume->kind != VOLUME_ORGAN)
			other->to[2] = -other->to[2];
		g_ptr_array_add (self->volumes, other);
	}
	for (i = 0; i < m; i++)
	{
		const Joint *joint = g_ptr_array_index (self->joints, i);
		gchar       *name = other_side (joint->name);
		Joint       *other;

		if (name == NULL)
			continue;
		other = g_memdup2 (joint, sizeof *joint);
		other->name = name;
		other->ends[2] = -other->ends[2];
		other->ends[5] = -other->ends[5];
		g_ptr_array_add (self->joints, other);
	}
}

static LrgAnatomy *
load_anatomy (const gchar  *data,
              gssize        length,
              const gchar  *source,
              GError      **error)
{
	static const gchar *const kinds[] = { "regions", "bones", "vessels", "organs" };
	g_autoptr(YamlParser) parser = yaml_parser_new ();
	g_autoptr(LrgAnatomy) self = g_object_new (LRG_TYPE_ANATOMY, NULL);
	g_autoptr(GError)     local = NULL;
	TerrainReader         rd;
	YamlMapping          *map;
	gboolean              both = FALSE;
	guint                 regions = 0;
	guint                 i;
	guint                 k;
	guint                 n;

	if (!yaml_parser_load_from_data (parser, data, length, &local))
	{
		g_set_error (error, LRG_ANATOMY_ERROR, LRG_ANATOMY_ERROR_PARSE, "%s: %s", source, local->message);
		return NULL;
	}
	rd.source = source;
	rd.domain = LRG_ANATOMY_ERROR;
	rd.code = LRG_ANATOMY_ERROR_PARSE;
	rd.error = error;
	if (!_lrg_terrain_rd_mapping (&rd, yaml_parser_get_root (parser), "/", &map))
		return NULL;
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *member = yaml_mapping_get_value (map, i);
		g_autofree gchar *p = g_strdup_printf ("/%s", key);
		YamlSequence     *list = NULL;
		gboolean          good = TRUE;

		if (g_str_equal (key, "version"))
			good = _lrg_terrain_rd_uint (&rd, member, p, 1, 1, &n);
		else if (g_str_equal (key, "height"))
			good = _lrg_terrain_rd_number (&rd, member, p, 0.01, 100.0, &self->height);
		else if (g_str_equal (key, "mass"))
			good = _lrg_terrain_rd_number (&rd, member, p, 0.001, 1e6, &self->mass);
		else if (g_str_equal (key, "mirror"))
			good = _lrg_terrain_rd_boolean (&rd, member, p, &both);
		else if (g_str_equal (key, "joints"))
			good = read_joints (self, &rd, member);
		else if (!g_str_equal (key, "name"))
		{
			for (k = 0; k < G_N_ELEMENTS (kinds) && !g_str_equal (key, kinds[k]); k++)
				;
			if (k == G_N_ELEMENTS (kinds))
				good = _lrg_terrain_rd_fail (&rd, p, "unknown key");
			else
				good = _lrg_terrain_rd_sequence (&rd, member, p, &list);
			for (n = 0; good && n < yaml_sequence_get_length (list); n++)
			{
				g_autofree gchar *q = g_strdup_printf ("%s[%u]", p, n);
				Volume           *volume = read_volume (&rd, yaml_sequence_get_element (list, n), q, (VolumeKind) k);

				good = volume != NULL;
				if (good)
					g_ptr_array_add (self->volumes, volume);
				regions += k == VOLUME_REGION;
			}
		}
		if (!good)
			return NULL;
	}
	if (regions == 0)
	{
		_lrg_terrain_rd_fail (&rd, "/regions", "missing: a body has at least one");
		return NULL;
	}
	if (both)
		mirror (self);
	return g_steal_pointer (&self);
}

LrgAnatomy *
lrg_anatomy_new_from_data (const gchar  *data,
                           gssize        length,
                           GError      **error)
{
	g_return_val_if_fail (data != NULL, NULL);
	return load_anatomy (data, length, "<data>", error);
}

LrgAnatomy *
lrg_anatomy_new_from_file (const gchar  *path,
                           GError      **error)
{
	g_autofree gchar *data = NULL;
	gsize             length = 0;

	g_return_val_if_fail (path != NULL, NULL);
	return g_file_get_contents (path, &data, &length, error) ? load_anatomy (data, (gssize) length, path, error) : NULL;
}

LrgAnatomy *
lrg_anatomy_new (void)
{
	static gsize       once = 0;
	static LrgAnatomy *adult = NULL;
	LrgAnatomy        *self;
	guint              i;

	/* everybody in a level has one: its text is read once, and each gets a copy that is
	 * fitted to their own rig */
	if (g_once_init_enter (&once))
	{
		g_autoptr(GError) error = NULL;

		adult = load_anatomy (default_data, -1, "adult", &error);
		if (adult == NULL)
			g_error ("the engine's own body: %s", error->message);
		g_once_init_leave (&once, 1);
	}
	self = g_object_new (LRG_TYPE_ANATOMY, NULL);
	self->height = adult->height;
	self->mass = adult->mass;
	for (i = 0; i < adult->volumes->len; i++)
	{
		Volume *volume = g_memdup2 (g_ptr_array_index (adult->volumes, i), sizeof (Volume));

		volume->name = g_strdup (volume->name);
		volume->bone = g_strdup (volume->bone);
		g_ptr_array_add (self->volumes, volume);
	}
	for (i = 0; i < adult->joints->len; i++)
	{
		Joint *joint = g_memdup2 (g_ptr_array_index (adult->joints, i), sizeof (Joint));

		joint->name = g_strdup (joint->name);
		g_ptr_array_add (self->joints, joint);
	}
	return self;
}

const gchar *
lrg_anatomy_get_default_data (void)
{
	return default_data;
}

static LrgOutfit *
load_outfit (const gchar  *data,
             gssize        length,
             const gchar  *source,
             GError      **error)
{
	g_autoptr(YamlParser) parser = yaml_parser_new ();
	g_autoptr(LrgOutfit)  self = lrg_outfit_new ();
	g_autoptr(GError)     local = NULL;
	TerrainReader         rd;
	YamlMapping          *map;
	YamlSequence         *list = NULL;
	guint                 i;
	guint                 k;

	if (!yaml_parser_load_from_data (parser, data, length, &local))
	{
		g_set_error (error, LRG_ANATOMY_ERROR, LRG_ANATOMY_ERROR_PARSE, "%s: %s", source, local->message);
		return NULL;
	}
	rd.source = source;
	rd.domain = LRG_ANATOMY_ERROR;
	rd.code = LRG_ANATOMY_ERROR_PARSE;
	rd.error = error;
	if (!_lrg_terrain_rd_mapping (&rd, yaml_parser_get_root (parser), "/", &map)
	    || !_lrg_terrain_rd_sequence (&rd, yaml_mapping_get_member (map, "worn"), "/worn", &list))
		return NULL;
	for (i = 0; i < yaml_sequence_get_length (list); i++)
	{
		static const gchar *const keys[] = { "name", "layers", "covers", "part" };
		const gchar              *words[4] = { NULL, NULL, NULL, NULL };
		g_autofree gchar         *p = g_strdup_printf ("/worn[%u]", i);
		YamlMapping              *one = NULL;

		if (!_lrg_terrain_rd_mapping (&rd, yaml_sequence_get_element (list, i), p, &one))
			return NULL;
		for (k = 0; k < G_N_ELEMENTS (keys); k++)
			if (yaml_mapping_has_member (one, keys[k]) && !_lrg_terrain_rd_string (&rd, yaml_mapping_get_member (one, keys[k]), p, &words[k]))
				return NULL;
		if (words[0] == NULL || words[1] == NULL || words[2] == NULL)
		{
			_lrg_terrain_rd_fail (&rd, p, "it needs name, layers and covers");
			return NULL;
		}
		if (lrg_outfit_add (self, words[0], words[1], words[2], words[3], &local) < 0)
		{
			_lrg_terrain_rd_fail (&rd, p, "%s", local->message);
			return NULL;
		}
	}
	return g_steal_pointer (&self);
}

LrgOutfit *
lrg_outfit_new_from_data (const gchar  *data,
                          gssize        length,
                          GError      **error)
{
	g_return_val_if_fail (data != NULL, NULL);
	return load_outfit (data, length, "<data>", error);
}

LrgOutfit *
lrg_outfit_new_from_file (const gchar  *path,
                          GError      **error)
{
	g_autofree gchar *data = NULL;
	gsize             length = 0;

	g_return_val_if_fail (path != NULL, NULL);
	return g_file_get_contents (path, &data, &length, error) ? load_outfit (data, (gssize) length, path, error) : NULL;
}

/* ==========================================================================
 * Onto a skeleton
 * ========================================================================== */

static const Joint *
find_joint (LrgAnatomy  *self,
            const gchar *name)
{
	guint i;

	for (i = 0; i < self->joints->len; i++)
	{
		const Joint *joint = g_ptr_array_index (self->joints, i);

		if (g_str_equal (joint->name, name))
			return joint;
	}
	return NULL;
}

/* p goes from beside the bone a to beside the bone b, by the least turn. */
static void
carry (const gfloat *a,
       const gfloat *b,
       gfloat        scale,
       gfloat       *p)
{
	gfloat u[3];
	gfloat v[3];
	gfloat q[3];
	gfloat w[3];
	gfloat c;
	gfloat lu;
	gfloat lv;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		u[k] = a[3 + k] - a[k];
		v[k] = b[3 + k] - b[k];
		q[k] = p[k] - a[k];
	}
	lu = sqrtf (dot (u, u));
	lv = sqrtf (dot (v, v));
	for (k = 0; k < 3; k++)
	{
		u[k] /= lu;
		v[k] /= lv;
	}
	c = dot (u, v);
	w[0] = u[1] * v[2] - u[2] * v[1];
	w[1] = u[2] * v[0] - u[0] * v[2];
	w[2] = u[0] * v[1] - u[1] * v[0];
	if (c > -0.999f)
	{
		/* Rodrigues: q c + w x q + w (w.q) / (1 + c) */
		const gfloat along = dot (w, q) / (1.0f + c);
		gfloat       turned[3];

		turned[0] = q[0] * c + w[1] * q[2] - w[2] * q[1] + w[0] * along;
		turned[1] = q[1] * c + w[2] * q[0] - w[0] * q[2] + w[1] * along;
		turned[2] = q[2] * c + w[0] * q[1] - w[1] * q[0] + w[2] * along;
		memcpy (q, turned, sizeof q);
	}
	for (k = 0; k < 3; k++)
		p[k] = b[k] + scale * q[k];
}

guint
lrg_anatomy_fit (LrgAnatomy *self,
                 LrgRig     *rig)
{
	const LrgRigBone *bones;
	guint             n_bones = 0;
	guint             i;
	guint             k;

	g_return_val_if_fail (LRG_IS_ANATOMY (self) && LRG_IS_RIG (rig), 0);

	bones = _lrg_rig_get_bones (rig, &n_bones);
	{
		/* somebody whose bones are longer is taller, and by the cube of that heavier:
		 * who is stout or thin says so (`body-mass` of wound3d) */
		gdouble were = 0.0;
		gdouble are = 0.0;

		for (i = 0; i < self->joints->len; i++)
		{
			const Joint *joint = g_ptr_array_index (self->joints, i);
			const gint   at = lrg_rig_find_bone (rig, joint->name);

			if (at < 0 || (guint) at >= n_bones)
				continue;
			were += sqrt (pow (joint->ends[3] - joint->ends[0], 2.0) + pow (joint->ends[4] - joint->ends[1], 2.0) + pow (joint->ends[5] - joint->ends[2], 2.0));
			are += sqrt (pow (bones[at].to[0] - bones[at].at[0], 2.0) + pow (bones[at].to[1] - bones[at].at[1], 2.0) + pow (bones[at].to[2] - bones[at].at[2], 2.0));
		}
		if (were > 1e-3 && are > 1e-3 && fabs (are / were - 1.0) > 1e-4)
		{
			self->height *= (gfloat) (are / were);
			self->mass *= (gfloat) pow (are / were, 3.0);
		}
	}
	for (i = self->volumes->len; i-- > 0;)
	{
		Volume      *volume = g_ptr_array_index (self->volumes, i);
		const Joint *joint = find_joint (self, volume->bone);
		gfloat       ends[6];
		gfloat       old = 0.0f;
		gfloat       now = 0.0f;
		gfloat       scale;
		gint         at = lrg_rig_find_bone (rig, volume->bone);

		if (at < 0 || (guint) at >= n_bones)
		{
			g_ptr_array_remove_index (self->volumes, i);
			continue;
		}
		volume->at_bone = at;
		if (joint == NULL)
			continue;
		memcpy (ends, bones[at].at, 3 * sizeof (gfloat));
		memcpy (ends + 3, bones[at].to, 3 * sizeof (gfloat));
		for (k = 0; k < 3; k++)
		{
			old += (joint->ends[3 + k] - joint->ends[k]) * (joint->ends[3 + k] - joint->ends[k]);
			now += (ends[3 + k] - ends[k]) * (ends[3 + k] - ends[k]);
		}
		if (!(old > 1e-10f) || !(now > 1e-10f) || memcmp (ends, joint->ends, sizeof ends) == 0)
			continue;
		scale = sqrtf (now / old);
		carry (joint->ends, ends, scale, volume->from);
		if (volume->kind != VOLUME_ORGAN)
			carry (joint->ends, ends, scale, volume->to);
		else
			for (k = 0; k < 3; k++)
				volume->to[k] *= scale;
		for (k = 0; k < 2; k++)
			volume->radii[k] *= scale;
		volume->skin *= scale;
		volume->fat *= scale;
		volume->shell *= scale;
		for (k = 0; k < 4; k++)
			volume->ribs[k] *= scale;
	}
	/* where they lie now is where the next rig finds them */
	for (i = 0; i < self->joints->len; i++)
	{
		Joint     *joint = g_ptr_array_index (self->joints, i);
		const gint at = lrg_rig_find_bone (rig, joint->name);

		if (at >= 0 && (guint) at < n_bones)
		{
			memcpy (joint->ends, bones[at].at, 3 * sizeof (gfloat));
			memcpy (joint->ends + 3, bones[at].to, 3 * sizeof (gfloat));
		}
	}
	self->fitted = TRUE;
	return self->volumes->len;
}

gdouble
lrg_anatomy_get_mass (LrgAnatomy *self)
{
	g_return_val_if_fail (LRG_IS_ANATOMY (self), 0.0);
	return self->mass;
}

gdouble
lrg_anatomy_get_height (LrgAnatomy *self)
{
	g_return_val_if_fail (LRG_IS_ANATOMY (self), 0.0);
	return self->height;
}

/* ==========================================================================
 * A bullet in tissue
 * ========================================================================== */

typedef struct
{
	gdouble density;
	gdouble stress;
} Stuff;

/* What a tissue weighs and bears: by the library, soft ones by gelatine. */
static void
stuff_init (Stuff            *stuff,
            LrgWoundSettings *settings)
{
	/* how much of what muscle bears: guesses; a lung is mostly air */
	static const struct
	{
		const gchar *material;
		gdouble      density;
		gdouble      share;
	} known[LRG_N_TISSUES] = {
		{ NULL, 1.2, 0.0 }, { "skin", 1109.0, 1.0 }, { "fat", 911.0, 0.5 }, { "muscle", 1090.0, 1.0 }, { "bone", 1908.0, 0.0 },
		{ NULL, 1060.0, 1.0 }, { NULL, 1060.0, 0.7 }, { "muscle", 1090.0, 1.0 }, { NULL, 394.0, 0.2 }, { "liver", 1079.0, 0.7 },
		{ NULL, 1046.0, 0.3 }
	};
	LrgSubstanceLibrary *library = lrg_substance_library_get_default ();
	const gdouble        soft = _lrg_wound_settings_k (settings, WOUND_K_TISSUE_STRESS);
	guint                i;

	for (i = 0; i < LRG_N_TISSUES; i++)
	{
		LrgSubstance *substance = known[i].material != NULL ? lrg_substance_library_get (library, known[i].material, NULL) : NULL;
		const gdouble density = substance != NULL ? lrg_substance_ask (substance, "density", NAN, NAN, NAN) : NAN;

		stuff[i].density = density > 0.0 ? density : known[i].density;
		stuff[i].stress = known[i].share * soft;
		if (i == LRG_TISSUE_BONE)
		{
			const gdouble strength = substance != NULL ? lrg_substance_ask (substance, "compressive-strength", NAN, NAN, NAN) : NAN;

			stuff[i].stress = _lrg_wound_settings_k (settings, WOUND_K_BONE_STRENGTH) * (strength > 0.0 ? strength : 155e6);
		}
	}
}

static gdouble
bullet_length (const LrgLoad *load)
{
	const gdouble area = 0.25 * G_PI * load->diameter * load->diameter;

	return load->length > 0.0 ? load->length : MAX (load->mass / (10000.0 * area), load->diameter);
}

/* What is left of a bullet that broke up is a jagged piece with no nose to go by: it
 * tumbles, and shows on the way what a body without a favourite side shows, a quarter of
 * its surface.  It lies at exactly a right angle from then on, which nothing else does. */
#define TUMBLES (G_PI_2)

static gboolean
is_piece (const LrgLoad *load,
          gdouble        yaw)
{
	return load->nose == LRG_LOAD_NOSE_FLAT && yaw == TUMBLES;
}

/* m2 it shows to where it goes */
static gdouble
shown (const LrgLoad *load,
       gdouble        yaw)
{
	const gdouble front = 0.25 * G_PI * load->diameter * load->diameter;
	const gdouble side = MAX (0.9 * bullet_length (load) * load->diameter, front);

	if (is_piece (load, yaw))
		return 0.25 * (2.0 * front + G_PI * load->diameter * bullet_length (load));

	return hypot (front * cos (yaw), side * sin (yaw));
}

static gdouble
go (LrgLoad          *load,
    LrgWoundSettings *settings,
    const Stuff      *stuff,
    gdouble           length,
    gdouble          *yaw)
{
	const gboolean pointed = load->nose == LRG_LOAD_NOSE_POINTED;
	const gdouble  neck = _lrg_wound_settings_k (settings, pointed ? WOUND_K_NECK_POINTED : WOUND_K_NECK_ROUND);
	const gdouble  round = _lrg_wound_settings_k (settings, WOUND_K_TISSUE_DRAG);
	const gdouble  blunt = MAX (round, _lrg_wound_settings_k (settings, WOUND_K_BLUNT_DRAG));
	const gdouble  aside = _lrg_wound_settings_k (settings, WOUND_K_SIDE_DRAG);
	/* a turned bullet is a pendulum on its head in syrup: tan (yaw / 2) grows with e^x;
	 * from 0.02 it is at 45 degrees after one neck */
	gdouble        by = bullet_length (load) > 1.3 * load->diameter   /* a ball has no side */
	                    ? log (tan (G_PI / 8.0) / tan (0.01)) / neck * stuff->density / 1090.0 : 0.0;
	const gdouble  opens = _lrg_wound_settings_k (settings, WOUND_K_OPENS_AT);
	gdouble        done = 0.0;

	while (done < length && load->speed > 0.0)
	{
		const gboolean piece = is_piece (load, *yaw);
		const gdouble  step = MIN (length - done, 1e-3);
		const gdouble  area = shown (load, *yaw);
		const gdouble  s = sin (*yaw);
		/* one that has turned round goes on with its base in front, and that is flat */
		const gdouble  front = *yaw > G_PI_2 || load->nose == LRG_LOAD_NOSE_FLAT ? blunt
		                       : load->nose == LRG_LOAD_NOSE_POINTED ? _lrg_wound_settings_k (settings, WOUND_K_POINTED_DRAG) : round;
		const gdouble  k = 0.5 * stuff->density * (piece ? blunt : front + (aside - front) * s * s);
		const gdouble  v2 = load->speed * load->speed;
		gboolean       breaks = FALSE;
		gdouble        left;

		if (k > 0.0)
		{
			const gdouble rest = stuff->stress / k;

			left = (v2 + rest) * exp (-2.0 * k * area * step / load->mass) - rest;
			if (left <= 0.0)
			{
				done += rest > 0.0 ? load->mass / (2.0 * k * area) * log1p (v2 / rest) : step;
				load->speed = 0.0;
				break;
			}
		}
		else
		{
			left = v2 - 2.0 * stuff->stress * area * step / load->mass;
			if (left <= 0.0)
			{
				done += load->mass * v2 / (2.0 * stuff->stress * area);
				load->speed = 0.0;
				break;
			}
		}
		load->speed = sqrt (left);
		/* what fills the hole in its nose pushes it open, by as much as that is wide */
		if (load->hollow > 0.0 && *yaw < G_PI_4 && 0.5 * stuff->density * v2 > opens)
		{
			const gdouble grows = MIN (load->hollow, step * _lrg_wound_settings_k (settings, WOUND_K_OPENS_IN) * MIN (0.5 * stuff->density * v2 / opens - 1.0, 1.0));
			const gdouble wide = load->diameter + grows;

			load->length = bullet_length (load) * (load->diameter * load->diameter) / (wide * wide);
			load->diameter = wide;
			load->hollow -= grows;
			/* once open that is no point any more; and what opens as fast as a rifle bullet does
			 * not hold together (from four fifths of the speed at which turning breaks one: a
			 * guess) */
			if (!(load->hollow > 0.0))
			{
				breaks = load->nose == LRG_LOAD_NOSE_POINTED && load->speed > 0.8 * _lrg_wound_settings_k (settings, WOUND_K_BREAK_SPEED);
				load->nose = LRG_LOAD_NOSE_ROUND;
			}
			/* a mushroom has no side any more */
			if (bullet_length (load) <= 1.3 * load->diameter)
				by = 0.0;
		}
		if (!piece)
			*yaw = 2.0 * atan (tan (0.5 * MIN (*yaw, 3.13)) * exp (by * step));
		done += step;
		/* a bar of steel does not */
		if (breaks || (load->nose == LRG_LOAD_NOSE_POINTED && load->core_mass < 0.3 * load->mass && s > 0.7 && load->speed > _lrg_wound_settings_k (settings, WOUND_K_BREAK_SPEED)))
		{
			const gdouble kept = 1.0 - _lrg_wound_settings_k (settings, WOUND_K_BREAK_SHARE);

			load->length = bullet_length (load) * kept;
			load->mass *= kept;
			load->nose = LRG_LOAD_NOSE_FLAT;
			*yaw = TUMBLES;
			if (!(load->mass > 0.0))
				load->speed = 0.0;
		}
	}
	return MIN (done, length);
}

static gboolean
is_bullet (const LrgLoad *load)
{
	return isfinite (load->mass) && load->mass > 0.0 && isfinite (load->diameter) && load->diameter > 1e-6 && load->diameter < 1.0
	       && isfinite (load->speed) && load->speed > 0.0 && load->speed < 1e5 && isfinite (load->length) && load->length >= 0.0;
}

gdouble
lrg_load_go_through_tissue (LrgLoad          *self,
                            LrgWoundSettings *settings,
                            LrgTissue         tissue,
                            gdouble           length,
                            gdouble          *yaw)
{
	Stuff   stuff[LRG_N_TISSUES];
	gdouble own = 0.02;

	g_return_val_if_fail (self != NULL && (guint) tissue < LRG_N_TISSUES, 0.0);

	if (!is_bullet (self) || !(length > 0.0))
		return 0.0;
	length = MIN (length, 100.0);
	if (yaw == NULL)
		yaw = &own;
	*yaw = isfinite (*yaw) ? CLAMP (*yaw, 1e-4, 3.13) : 0.02;
	if (tissue == LRG_TISSUE_NONE)
		return length;
	stuff_init (stuff, settings);
	return go (self, settings, &stuff[tissue], length, yaw);
}

gdouble
lrg_load_go_through_liquid (LrgLoad          *self,
                            LrgWoundSettings *settings,
                            gdouble           density,
                            gdouble           length,
                            gdouble          *yaw)
{
	Stuff   stuff = { density, 0.0 };
	gdouble own = 0.02, done = 0.0;

	g_return_val_if_fail (self != NULL, 0.0);

	if (!is_bullet (self) || !(length > 0.0) || !isfinite (density) || !(density > 0.0) || density > 1e5)
		return 0.0;
	length = MIN (length, 1000.0);
	if (yaw == NULL)
		yaw = &own;
	*yaw = isfinite (*yaw) ? CLAMP (*yaw, 1e-4, 3.13) : 0.02;
	/* nothing holds it there, so it would go on for ever, slower and slower */
	while (done < length && self->speed > 30.0)
		done += go (self, settings, &stuff, MIN (length - done, 0.02), yaw);
	return MIN (done, length);
}

/* ==========================================================================
 * A shot
 * ========================================================================== */

/* The bullet's way in the space of one volume's bone at rest. */
typedef struct
{
	const Volume *volume;
	gfloat        from[3];
	gfloat        way[3];
	gfloat        axis[3];     /* of a bullet that says so */
} Ray;

static void
into_rest (const gfloat *m,
           const gfloat *p,
           gboolean      is_way,
           gfloat       *out)
{
	gfloat q[3];
	guint  k;

	for (k = 0; k < 3; k++)
		q[k] = p[k] - (is_way ? 0.0f : m[12 + k]);
	for (k = 0; k < 3; k++)
	{
		const gfloat *row = m + 4 * k;
		const gfloat  square = dot (row, row);

		out[k] = dot (row, q) / MAX (square, 1e-12f);
	}
}

static const Volume *
region_at (const Ray *rays,
           guint      n,
           gdouble    s,
           gfloat    *out_far,
           gfloat    *out_place)
{
	const Volume *best = NULL;
	gfloat        least = G_MAXFLOAT;
	guint         i;
	guint         k;

	for (i = 0; i < n; i++)
	{
		gfloat p[3];
		gfloat far;

		if (rays[i].volume->kind != VOLUME_REGION)
			continue;
		for (k = 0; k < 3; k++)
			p[k] = rays[i].from[k] + (gfloat) s * rays[i].way[k];
		far = outside (rays[i].volume, p, NULL);
		if (far < least)
		{
			least = far;
			best = rays[i].volume;
			if (out_place != NULL)
				memcpy (out_place, p, sizeof p);
		}
	}
	*out_far = least;
	return best;
}

/* What is at @p, @depth below the skin of @region; rays of the others: at @s. */
static LrgTissue
tissue_in (const Volume *region,
           const gfloat *p,
           gfloat        depth,
           const Ray    *rays,
           guint         n,
           gdouble       s)
{
	LrgTissue found = LRG_TISSUE_MUSCLE;
	guint     i;
	guint     k;

	if (depth < region->skin)
		return LRG_TISSUE_SKIN;
	for (i = 0; i < n; i++)
	{
		const Volume *volume = rays[i].volume;
		gfloat        q[3];
		gfloat        far;

		if (volume->kind == VOLUME_REGION)
			continue;
		for (k = 0; k < 3; k++)
			q[k] = rays[i].from[k] + (gfloat) s * rays[i].way[k];
		far = outside (volume, q, NULL);
		if (far >= 0.0f)
			continue;
		if (volume->kind == VOLUME_VESSEL)
			return volume->tissue;
		if (volume->kind == VOLUME_BONE && (volume->shell <= 0.0f || far > -volume->shell))
			return LRG_TISSUE_BONE;
		if (volume->kind == VOLUME_ORGAN && found != LRG_TISSUE_HEART)
			found = volume->tissue;
	}
	if (region->ribs[1] > 0.0f && depth > region->ribs[0] && depth < region->ribs[0] + region->ribs[1])
	{
		/* they slope down to the front */
		const gfloat at = (p[1] + 0.35f * p[0]) / region->ribs[2];

		if ((at - floorf (at)) * region->ribs[2] < region->ribs[3])
			return LRG_TISSUE_BONE;
	}
	if (found != LRG_TISSUE_MUSCLE)
		return found;
	return depth < region->skin + region->fat ? LRG_TISSUE_FAT : LRG_TISSUE_MUSCLE;
}

LrgTissue
lrg_anatomy_get_tissue_at (LrgAnatomy   *self,
                           const gfloat *rest,
                           const gchar **region)
{
	g_autofree Ray *rays = NULL;
	const Volume   *in;
	gfloat          far = 0.0f;
	guint           i;

	g_return_val_if_fail (LRG_IS_ANATOMY (self) && rest != NULL, LRG_TISSUE_NONE);

	rays = g_new0 (Ray, self->volumes->len);
	for (i = 0; i < self->volumes->len; i++)
	{
		rays[i].volume = g_ptr_array_index (self->volumes, i);
		memcpy (rays[i].from, rest, 3 * sizeof (gfloat));
	}
	in = region_at (rays, self->volumes->len, 0.0, &far, NULL);
	if (region != NULL)
		*region = in != NULL && far < 0.0f ? in->name : NULL;
	return in == NULL || !(far < 0.0f) ? LRG_TISSUE_NONE : tissue_in (in, rest, -far, rays, self->volumes->len, 0.0);
}

void
_lrg_anatomy_get_outward (LrgAnatomy   *self,
                          const gfloat *rest,
                          gfloat       *normal)
{
	gfloat least = G_MAXFLOAT;
	guint  i;

	normal[0] = normal[1] = normal[2] = 0.0f;
	for (i = 0; i < self->volumes->len; i++)
	{
		const Volume *volume = g_ptr_array_index (self->volumes, i);
		gfloat        n[3];
		gfloat        far;

		if (volume->kind != VOLUME_REGION)
			continue;
		far = outside (volume, rest, n);
		if (far < least)
		{
			least = far;
			memcpy (normal, n, sizeof n);
		}
	}
}

/* Which region a place at the skin belongs to, NULL for nobody's. */
const gchar *
_lrg_anatomy_find_region (LrgAnatomy   *self,
                          const gfloat *rest)
{
	const gchar *name = NULL;
	gfloat       least = G_MAXFLOAT;
	guint        i;

	for (i = 0; i < self->volumes->len; i++)
	{
		const Volume *volume = g_ptr_array_index (self->volumes, i);
		const gfloat  far = volume->kind == VOLUME_REGION ? outside (volume, rest, NULL) : G_MAXFLOAT;

		if (far < least)
		{
			least = far;
			name = volume->name;
		}
	}
	return name;
}

/* A ball round all of it, as it stands or lies. */
void
_lrg_anatomy_get_ball (LrgAnatomy   *self,
                       const gfloat *palette,
                       guint         n_bones,
                       gfloat       *middle,
                       gfloat       *radius)
{
	gfloat low[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
	gfloat high[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	gfloat sum = 0.0f;
	guint  i;
	guint  j;
	guint  k;

	for (i = 0; i < self->volumes->len; i++)
	{
		const Volume *volume = g_ptr_array_index (self->volumes, i);
		const gfloat *m = palette != NULL && volume->at_bone >= 0 && (guint) volume->at_bone < n_bones ? palette + 16 * volume->at_bone : palette;
		const gfloat  scale = m != NULL ? sqrtf (dot (m, m)) : 1.0f;
		const gfloat  r = scale * MAX (volume->radii[0], volume->radii[1]) * MAX (volume->flat, 1.0f);

		if (volume->kind != VOLUME_REGION)
			continue;
		for (j = 0; j < 2; j++)
		{
			const gfloat *p = j == 0 ? volume->from : volume->to;

			for (k = 0; k < 3; k++)
			{
				const gfloat q = m != NULL ? m[k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2] + m[12 + k] : p[k];

				low[k] = MIN (low[k], q - r);
				high[k] = MAX (high[k], q + r);
			}
		}
	}
	for (k = 0; k < 3; k++)
	{
		middle[k] = low[k] <= high[k] ? 0.5f * (low[k] + high[k]) : 0.0f;
		sum += low[k] <= high[k] ? (high[k] - low[k]) * (high[k] - low[k]) : 0.0f;
	}
	*radius = 0.5f * sqrtf (sum);
}

gboolean
_lrg_anatomy_get_region (LrgAnatomy  *self,
                         const gchar *name,
                         gfloat      *out_from,
                         gfloat      *out_to,
                         gfloat      *out_radii,
                         gfloat      *out_flat,
                         gfloat      *out_skin,
                         gfloat      *out_fat,
                         gint        *out_bone)
{
	guint i;

	for (i = 0; i < self->volumes->len; i++)
	{
		const Volume *volume = g_ptr_array_index (self->volumes, i);

		if (volume->kind != VOLUME_REGION || !g_str_equal (volume->name, name))
			continue;
		memcpy (out_from, volume->from, sizeof volume->from);
		memcpy (out_to, volume->to, sizeof volume->to);
		memcpy (out_radii, volume->radii, sizeof volume->radii);
		*out_flat = volume->flat > 0.0f ? volume->flat : 1.0f;
		*out_skin = volume->skin;
		*out_fat = volume->fat;
		*out_bone = volume->at_bone;
		return TRUE;
	}
	return FALSE;
}

/* m3 that a square metre of torn flesh loses until it has clotted, by "seep", "clot-time" and
 * "clot-power" as they are by default: 8e-5 times the integral of 1 / (1 + (t / 180)^3) */
#define LOST_BY_AREA (8e-5 * 180.0 * 1.2092)
#define THIGH_LOSES  (1.2e-3)      /* m3 into a broken thigh: ATLS teaches 1 to 1.5 l */
#define THIGH        (4.6e-3)      /* m3 of the thigh of the usual body */
#define TRUNK_LOSES  (0.6e-3)      /* m3 past some broken ribs.  A guess */
#define SCALP_LOSES  (0.1e-3)      /* m3 out of a split scalp.  A guess */
#define SPLIT        (0.04f)       /* m that the skin splits.  A guess */

gboolean
lrg_anatomy_injure (LrgAnatomy    *self,
                    const gchar   *region,
                    gdouble        severity,
                    LrgWoundTrack *out)
{
	const Volume *is = NULL;
	gfloat        middle[3], p[3], normal[3];
	gdouble       r, length = 0.0, loses;
	guint         i, k;

	g_return_val_if_fail (LRG_IS_ANATOMY (self) && region != NULL && out != NULL, FALSE);

	memset (out, 0, sizeof *out);
	out->stopped_by = -1;
	out->bone_in = out->bone_out = -1;
	for (i = 0; i < self->volumes->len && is == NULL; i++)
	{
		const Volume *volume = g_ptr_array_index (self->volumes, i);

		if (volume->kind == VOLUME_REGION && g_str_equal (volume->name, region))
			is = volume;
	}
	if (is == NULL || !(severity > 0.0))
		return FALSE;
	severity = MIN (severity, 1.0);
	for (k = 0; k < 3; k++)
	{
		const gdouble d = (gdouble) (is->to[k] - is->from[k]);

		middle[k] = 0.5f * (is->from[k] + is->to[k]);
		length += d * d;
	}
	length = sqrt (length);
	r = 0.5 * (gdouble) (is->radii[0] + is->radii[1]);

	/* at the front, which is what goes forward */
	memcpy (p, middle, sizeof p);
	p[0] += 2.0f * (gfloat) r;
	for (i = 0; i < 40; i++)
	{
		const gfloat away = outside (is, p, normal);

		p[0] -= away;
		if (fabsf (away) < 1e-5f)
			break;
	}
	(void) outside (is, p, normal);
	g_strlcpy (out->region, is->name, sizeof out->region);
	out->bone_in = out->bone_out = is->at_bone;
	out->trunk = is->trunk;
	memcpy (out->entry, p, sizeof p);
	memcpy (out->entry_rest, p, sizeof p);
	memcpy (out->entry_normal, normal, sizeof normal);
	memcpy (out->exit, p, sizeof p);
	memcpy (out->exit_rest, p, sizeof p);
	memcpy (out->exit_normal, normal, sizeof normal);
	out->direction[0] = -1.0f;
	if (g_str_equal (region, "head"))
	{
		const gfloat split = SPLIT * (gfloat) severity;

		out->outcome = LRG_WOUND_OUTCOME_GRAZE;
		out->depth = (gdouble) split;
		out->entry_rest[2] -= 0.5f * split;
		out->exit_rest[2] += 0.5f * split;
		memcpy (out->entry, out->entry_rest, sizeof p);
		memcpy (out->exit, out->exit_rest, sizeof p);
		out->through[LRG_TISSUE_SKIN] = out->depth;
		/* a graze bleeds a quarter as much ("graze-seep") */
		out->torn = 4.0 * severity * SCALP_LOSES / LOST_BY_AREA;
		return TRUE;
	}
	out->outcome = LRG_WOUND_OUTCOME_CLOSED;
	out->bone_hit = !is->trunk || is->ribs[0] > 0.0f;
	loses = is->trunk ? TRUNK_LOSES : MIN (THIGH_LOSES * G_PI * r * r * length / THIGH, THIGH_LOSES * 1.25);
	out->torn = severity * loses / LOST_BY_AREA;
	return TRUE;
}

gfloat
_lrg_anatomy_get_way_to_bone (LrgAnatomy   *self,
                              const gfloat *rest,
                              const gfloat *way,
                              gfloat        most)
{
	gfloat at = 0.0f;
	guint  i;

	/* on the way by steps as long as there is nothing for certain */
	while (at < most)
	{
		const gfloat p[3] = { rest[0] + at * way[0], rest[1] + at * way[1], rest[2] + at * way[2] };
		gfloat       least = most;

		for (i = 0; i < self->volumes->len; i++)
		{
			const Volume *volume = g_ptr_array_index (self->volumes, i);

			if (volume->kind == VOLUME_BONE)
				least = MIN (least, outside (volume, p, NULL));
		}
		if (least < 0.0005f)
			break;
		at += least;
	}
	return MIN (at, most);
}

gint
_lrg_anatomy_find_bone (LrgAnatomy   *self,
                        const gfloat *rest)
{
	gfloat least = G_MAXFLOAT;
	gint   bone = -1;
	guint  i;

	for (i = 0; i < self->volumes->len; i++)
	{
		const Volume *volume = g_ptr_array_index (self->volumes, i);
		gfloat        far;

		if (volume->kind != VOLUME_REGION)
			continue;
		far = outside (volume, rest, NULL);
		if (far < least)
		{
			least = far;
			bone = volume->at_bone;
		}
	}
	return bone;
}

gdouble
lrg_load_get_backface (const LrgLoad *self,
                       gdouble        weight)
{
	gdouble plate, radius, along, energy;

	g_return_val_if_fail (self != NULL, 0.0);

	weight = isfinite (weight) ? CLAMP (weight, 0.0, 1e4) : 0.0;
	if (!isfinite (self->mass) || !(self->mass > 0.0) || !isfinite (self->speed) || !(self->speed > 0.0))
		return 0.0;
	/* from cloth to a plate that does not bend: 10 to 25 kg/m2 (a guess) */
	plate = CLAMP ((weight - 10.0) / 15.0, 0.0, 1.0);
	radius = 0.035 * (1.0 + plate);
	along = self->mass + weight * G_PI * radius * radius;
	energy = 0.5 * self->mass * self->speed * self->mass * self->speed / along;
	return 0.00595 * cbrt (energy);
}

/* armour of alumina or carbide, not a cup */
static gboolean
is_ceramic (LrgSubstance *substance)
{
	return lrg_substance_ask (substance, "compressive-strength", NAN, NAN, NAN) > 1.5e9 && lrg_substance_ask (substance, "toughness", NAN, NAN, NAN) < 2e7;
}

static gboolean
hit_before (const Garment *garment,
            const gfloat  *at,
            gdouble        within)
{
	guint i, k;

	for (i = 0; i + 2u < garment->hits->len; i += 3u)
	{
		gdouble square = 0.0;

		for (k = 0; k < 3; k++)
			square += (gdouble) ((g_array_index (garment->hits, gfloat, i + k) - at[k]) * (g_array_index (garment->hits, gfloat, i + k) - at[k]));
		if (square < within * within)
			return TRUE;
	}
	return FALSE;
}

/* Through what is worn over @region: from the outside in, or out again.  Returns the
 * garment that stopped it, or -1. */
static gint
through_clothes (LrgOutfit    *outfit,
                 const gchar  *region,
                 LrgLoad      *load,
                 gdouble       angle,
                 gboolean      outwards,
                 LrgWoundSettings *settings,
                 const gfloat *place,
                 guint        *holes,
                 gdouble      *dent)
{
	const gdouble behind = _lrg_wound_settings_k (settings, WOUND_K_BEHIND_ARMOUR);
	guint n = outfit != NULL ? outfit->garments->len : 0;
	guint i;

	load->angle = CLAMP (angle, 0.0, 1.4);
	for (i = 0; i < n; i++)
	{
		const guint                 at = outwards ? i : n - 1 - i;
		const Garment              *garment = g_ptr_array_index (outfit->garments, at);
		g_autoptr(LrgFailurePanel)  panel = NULL;
		g_autoptr(GArray)           marks = NULL;
		const LrgFailureMark       *last;
		const guint                 n_layers = lrg_layers_get_n (garment->layers);
		const LrgLoad               came = *load;
		const gdouble               whole = hit_before (garment, place, _lrg_wound_settings_k (settings, WOUND_K_ARMOUR_SPACING)) ? 1.0 / 3.0 : 1.0;
		gdouble                     weight = 0.0;
		gboolean                    ceramic = FALSE;
		guint                       k;

		if (!lrg_outfit_covers (outfit, at, region))
			continue;
		panel = lrg_failure_panel_new (0.4, 0.4, FALSE);
		for (k = 0; k < n_layers; k++)
		{
			const guint   layer = outwards ? n_layers - 1 - k : k;
			LrgSubstance *substance = lrg_layers_get_substance (garment->layers, layer);

			if (substance != NULL)
			{
				const gdouble  thick = lrg_layers_get_thickness (garment->layers, layer);
				const gboolean hard = is_ceramic (substance);

				ceramic |= hard;
				weight += thick * lrg_substance_ask (substance, "density", NAN, NAN, NAN);
				lrg_failure_panel_add_layer (panel, lrg_substance_ask, substance, hard ? whole * thick : thick, 0.0);
			}
		}
		if (lrg_failure_panel_get_n_layers (panel) == 0)
			continue;
		marks = lrg_failure_panel_strike (panel, load);
		if (marks == NULL || marks->len == 0)
			continue;
		last = &g_array_index (marks, LrgFailureMark, marks->len - 1);
		(*holes)++;
		if (ceramic && !outwards)
			g_array_append_vals (garment->hits, place, 3);
		if (marks->len < lrg_failure_panel_get_n_layers (panel) || !last->through || !(last->speed_out > 0.0))
		{
			for (k = 0; k < marks->len; k++)
				*dent = MAX (*dent, g_array_index (marks, LrgFailureMark, k).dent_depth);
			/* a shirt is no armour */
			if (behind > 0.0 && weight >= 2.0)
				*dent = behind * lrg_load_get_backface (&came, weight);
			load->speed = 0.0;
			return (gint) at;
		}
		if (last->bare)
			lrg_load_follow (load, last);
		load->speed = MIN (last->speed_out, load->speed);
		load->mass = CLAMP (last->mass_out, 0.0, load->mass);
		load->diameter = MAX (last->diameter_out, load->diameter);
		if (last->length_out > 0.0)
			load->length = last->length_out;
		if (!is_bullet (load))
		{
			load->speed = 0.0;
			return (gint) at;
		}
	}
	return -1;
}

/* m/s that skin stops */
static gdouble
skin_speed (LrgWoundSettings *settings,
            const LrgLoad    *load,
            gdouble           yaw)
{
	const gdouble by_area = load->mass / shown (load, yaw);

	return _lrg_wound_settings_k (settings, WOUND_K_SKIN_SPEED) * pow (by_area, -_lrg_wound_settings_k (settings, WOUND_K_SKIN_POWER));
}

/* The bullet meets skin: whether it gets through. */
static gboolean
through_skin (LrgWoundSettings *settings,
              LrgLoad          *load,
              gdouble           yaw)
{
	const gdouble need = skin_speed (settings, load, yaw);

	if (load->speed <= need)
	{
		load->speed = 0.0;
		return FALSE;
	}
	load->speed = sqrt (load->speed * load->speed - need * need);
	return TRUE;
}

static void
note_vessels (const Ray     *rays,
              guint          n,
              gdouble        s,
              gdouble        reach,
              gfloat        *cut)
{
	guint i;
	guint k;

	for (i = 0; i < n; i++)
	{
		const Volume *volume = rays[i].volume;
		gfloat        q[3];
		gfloat        r;
		gfloat        far;

		if (volume->kind != VOLUME_VESSEL)
			continue;
		for (k = 0; k < 3; k++)
			q[k] = rays[i].from[k] + (gfloat) s * rays[i].way[k];
		r = 0.5f * (volume->radii[0] + volume->radii[1]);
		far = outside (volume, q, NULL);
		cut[i] = MAX (cut[i], CLAMP (((gfloat) reach - far) / (2.0f * r), 0.0f, 1.0f));
	}
}

static void
count_vessels (const Ray     *rays,
               guint          n,
               const gfloat  *cut,
               gdouble        reach,
               LrgWoundTrack *track)
{
	gdouble largest = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
	{
		const Volume *volume = rays[i].volume;
		const gdouble r = 0.5 * (volume->radii[0] + volume->radii[1]);
		gdouble       open;

		if (volume->kind != VOLUME_VESSEL || cut[i] <= 0.0f)
			continue;
		/* cut through: two ends; else a slit along the way of the bullet */
		open = cut[i] > 0.85f ? 2.0 * G_PI * r * r : MIN (G_PI * 0.5 * cut[i] * r * 2.0 * reach, 2.0 * G_PI * r * r);
		if (volume->tissue == LRG_TISSUE_ARTERY)
		{
			track->artery_opening += open;
			if (r > track->artery_radius)
			{
				track->artery_radius = r;
				g_strlcpy (track->artery, volume->name, sizeof track->artery);
			}
		}
		else
		{
			track->vein_opening += open;
			if (r > largest)
			{
				largest = r;
				g_strlcpy (track->vein, volume->name, sizeof track->vein);
			}
		}
	}
}

/* How a bullet that is turned by @yaw lies in the hole it makes in @region: half of what it
 * is longer than wide, across its way, on the side its axis was turned to. */
static void
lie_across (const LrgLoad *load,
            const Ray     *rays,
            guint          n,
            const Volume  *region,
            gdouble        yaw,
            gfloat        *out)
{
	const gdouble half = 0.5 * MAX (bullet_length (load) - load->diameter, 0.0) * sin (yaw);
	guint         i;
	guint         k;

	for (i = 0; i < n; i++)
	{
		const gfloat *way = rays[i].way;
		const gfloat  square = dot (way, way);
		gfloat        across[3];
		gfloat        size;

		if (rays[i].volume != region || !(square > 0.0f))
			continue;
		for (k = 0; k < 3; k++)
			across[k] = rays[i].axis[k] - way[k] * dot (rays[i].axis, way) / square;
		size = sqrtf (dot (across, across));
		for (k = 0; k < 3 && size > 1e-6f; k++)
			out[k] = (gfloat) half * across[k] / size;
		return;
	}
}

/* One way in.  @s: where it touches the body; returns where it is when it is done. */
static gdouble
go_through_body (LrgAnatomy       *self,
                 LrgOutfit        *outfit,
                 LrgWoundSettings *settings,
                 const Stuff      *stuff,
                 const Ray        *rays,
                 guint             n,
                 const gfloat     *from,
                 const gfloat     *way,
                 LrgLoad          *load,
                 gdouble           s,
                 gdouble          *yaw,
                 LrgWoundTrack    *track)
{
	g_autofree gfloat *cut = g_new0 (gfloat, n);
	const Volume      *region;
	const Volume      *last;
	gdouble            deepest = 0.0;
	gdouble            widest = 0.0;
	gdouble            begin = s;
	gdouble            came;
	gfloat             far = 0.0f;
	gfloat             p[3];
	guint              i;
	guint              k;

	memset (track, 0, sizeof *track);
	track->stopped_by = -1;
	track->bone_in = track->bone_out = -1;
	region = last = region_at (rays, n, s, &far, p);
	g_strlcpy (track->region, region->name, sizeof track->region);
	track->trunk = region->trunk;
	track->bone_in = region->at_bone;
	memcpy (track->entry_rest, p, sizeof p);
	(void) outside (region, p, track->entry_normal);
	for (k = 0; k < 3; k++)
		track->entry[k] = from[k] + (gfloat) s * way[k];
	for (i = 0; i < n; i++)
		if (rays[i].volume == region)
			memcpy (track->direction, rays[i].way, sizeof track->direction);
	track->speed_in = load->speed;
	came = lrg_load_get_energy (load);
	memcpy (track->exit, track->entry, sizeof track->exit);
	memcpy (track->exit_rest, track->entry_rest, sizeof track->exit_rest);
	memcpy (track->exit_normal, track->entry_normal, sizeof track->exit_normal);
	track->bone_out = track->bone_in;

	track->stopped_by = through_clothes (outfit, region->name, load, acos (CLAMP (fabs (dot (track->direction, track->entry_normal)), 0.0f, 1.0f)),
	                                     FALSE, settings, track->entry_rest, &track->garments_in, &track->dent);
	track->energy_worn = came - lrg_load_get_energy (load);
	track->speed_skin = load->speed;
	track->mass_out = load->mass;
	if (track->stopped_by >= 0)
	{
		track->outcome = LRG_WOUND_OUTCOME_STOPPED;
		return s;
	}
	if (!through_skin (settings, load, *yaw))
	{
		track->outcome = LRG_WOUND_OUTCOME_BRUISE;
		track->energy_body = came - track->energy_worn;
		return s;
	}
	/* skin gives before it parts: the hole is a little narrower than what made it */
	track->hole_in = 0.9 * sqrt (shown (load, *yaw) / G_PI);
	if (load->yaw > 0.05)
		lie_across (load, rays, n, region, *yaw, track->lie_in);
	while (load->speed > 0.0)
	{
		const gdouble reach = sqrt (shown (load, *yaw) / G_PI);
		const gdouble was = load->mass;
		LrgTissue     tissue;
		gdouble       went;

		region = region_at (rays, n, s + 0.5 * STEP, &far, p);
		if (!(far < 0.0f))
			break;
		last = region;
		track->trunk |= region->trunk;
		deepest = MAX (deepest, -(gdouble) far);
		widest = MAX (widest, reach);
		tissue = tissue_in (region, p, -far, rays, n, s + 0.5 * STEP);
		note_vessels (rays, n, s + 0.5 * STEP, reach, cut);
		went = go (load, settings, &stuff[tissue], STEP, yaw);
		track->broke |= load->mass < was;
		track->through[tissue] += went;
		track->bone_hit |= tissue == LRG_TISSUE_BONE;
		if (tissue == LRG_TISSUE_LIVER || tissue == LRG_TISSUE_LUNG || tissue == LRG_TISSUE_BRAIN)
			track->organ_torn += 2.0 * G_PI * reach * went;
		else if (tissue != LRG_TISSUE_BONE)
			track->torn += 2.0 * G_PI * reach * went;
		s += went;
		if (s - begin > 100.0)
			break;
	}
	count_vessels (rays, n, cut, widest, track);
	/* a hole in the heart is one in the largest artery there is */
	if (track->through[LRG_TISSUE_HEART] > 0.0)
		track->artery_opening += 2.0 * G_PI * widest * widest;
	track->depth = s - begin;
	track->yaw_out = *yaw;
	(void) region_at (rays, n, s, &far, p);
	for (i = 0; i < n; i++)
		if (rays[i].volume == last)
			for (k = 0; k < 3; k++)
				track->exit_rest[k] = rays[i].from[k] + (gfloat) s * rays[i].way[k];
	(void) outside (last, track->exit_rest, track->exit_normal);
	track->bone_out = last->at_bone;
	for (k = 0; k < 3; k++)
		track->exit[k] = from[k] + (gfloat) s * way[k];
	if (load->speed > 0.0 && through_skin (settings, load, *yaw))
	{
		const gdouble before = lrg_load_get_energy (load);

		track->outcome = LRG_WOUND_OUTCOME_THROUGH;
		/* pieces of bone go out with it: a guess */
		track->hole_out = (track->bone_hit ? 1.6 : 1.1) * sqrt (shown (load, *yaw) / G_PI);
		if (load->yaw > 0.05)
			lie_across (load, rays, n, last, *yaw, track->lie_out);
		track->energy_body = came - track->energy_worn - before;
		(void) through_clothes (outfit, last->name, load, acos (CLAMP (fabs (dot (track->direction, track->exit_normal)), 0.0f, 1.0f)),
		                        TRUE, settings, track->exit_rest, &track->garments_out, &track->dent);
		track->energy_out = lrg_load_get_energy (load);
		track->energy_worn += before - track->energy_out;
		track->speed_out = load->speed;
	}
	else
	{
		track->outcome = LRG_WOUND_OUTCOME_LODGED;
		track->energy_body = came - track->energy_worn;
		load->speed = 0.0;
	}
	if (deepest < _lrg_wound_settings_k (settings, WOUND_K_GRAZE_DEPTH))
		track->outcome = LRG_WOUND_OUTCOME_GRAZE;
	track->mass_out = load->mass;
	return s;
}

GArray *
lrg_anatomy_shoot (LrgAnatomy       *self,
                   LrgOutfit        *outfit,
                   LrgWoundSettings *settings,
                   const gfloat     *palette,
                   guint             n_bones,
                   const gfloat     *from,
                   const gfloat     *direction,
                   const LrgLoad    *load)
{
	return _lrg_anatomy_shoot_within (self, outfit, settings, palette, n_bones, from, direction, G_MAXDOUBLE, load);
}

/* The same, for a bullet that meets something else after @within metres. */
GArray *
_lrg_anatomy_shoot_within (LrgAnatomy       *self,
                           LrgOutfit        *outfit,
                           LrgWoundSettings *settings,
                           const gfloat     *palette,
                           guint             n_bones,
                           const gfloat     *from,
                           const gfloat     *direction,
                           gdouble           within,
                           const LrgLoad    *load)
{
	GArray         *tracks = g_array_new (FALSE, FALSE, sizeof (LrgWoundTrack));
	g_autofree Ray *rays = NULL;
	Stuff           stuff[LRG_N_TISSUES];
	LrgLoad         bullet;
	gfloat          way[3];
	gfloat          length;
	gdouble         end = 0.0;
	gdouble         s = 0.0;
	/* a flight that says how it comes does not come straighter than the necks are measured from */
	gdouble         yaw = load != NULL && load->yaw > 0.02 ? MIN (load->yaw, 3.13) : 0.02;
	guint           n = 0;
	guint           i;
	guint           k;
	guint           turn;

	g_return_val_if_fail (LRG_IS_ANATOMY (self) && from != NULL && direction != NULL && load != NULL, tracks);
	g_return_val_if_fail (outfit == NULL || LRG_IS_OUTFIT (outfit), tracks);

	length = sqrtf (dot (direction, direction));
	if (load->kind != LRG_LOAD_PROJECTILE || !is_bullet (load) || !isfinite (length) || !(length > 0.0f)
	    || !isfinite (from[0]) || !isfinite (from[1]) || !isfinite (from[2]))
		return tracks;
	for (k = 0; k < 3; k++)
		way[k] = direction[k] / length;
	bullet = *load;
	rays = g_new0 (Ray, self->volumes->len);
	for (i = 0; i < self->volumes->len; i++)
	{
		const Volume *volume = g_ptr_array_index (self->volumes, i);
		Ray          *ray = &rays[n];
		gfloat        q[3];
		gfloat        big;

		if (palette != NULL && (volume->at_bone < 0 || (guint) volume->at_bone >= n_bones))
			continue;
		ray->volume = volume;
		if (palette != NULL)
		{
			into_rest (palette + 16 * volume->at_bone, from, FALSE, ray->from);
			into_rest (palette + 16 * volume->at_bone, way, TRUE, ray->way);
		}
		else
		{
			memcpy (ray->from, from, sizeof ray->from);
			memcpy (ray->way, way, sizeof ray->way);
		}
		if (load->yaw > 0.0)
		{
			const gfloat axis[3] = { (gfloat) load->axis[0], (gfloat) load->axis[1], (gfloat) load->axis[2] };

			if (palette != NULL)
				into_rest (palette + 16 * volume->at_bone, axis, TRUE, ray->axis);
			else
				memcpy (ray->axis, axis, sizeof ray->axis);
		}
		if (!isfinite (ray->from[0] + ray->from[1] + ray->from[2] + ray->way[0] + ray->way[1] + ray->way[2]))
			continue;
		n++;
		if (volume->kind != VOLUME_REGION)
			continue;
		for (k = 0; k < 3; k++)
			q[k] = volume->from[k] - ray->from[k];
		big = MAX (volume->radii[0], volume->radii[1]) * MAX (volume->flat, 1.0f);
		for (k = 0; k < 3; k++)
			big += fabsf (volume->to[k] - volume->from[k]);
		/* in metres of the world, of which a larger body has more */
		end = MAX (end, ((gdouble) dot (q, ray->way) + big * sqrtf (dot (ray->way, ray->way))) / MAX (dot (ray->way, ray->way), 1e-12f));
	}
	stuff_init (stuff, settings);
	end = MIN (end, within);
	for (turn = 0; turn < 100000 && s < end && bullet.speed > 0.0; turn++)
	{
		gfloat        far = 0.0f;
		LrgWoundTrack track;

		if (region_at (rays, n, s, &far, NULL) == NULL)
			break;
		/* the distance to a flat body is near enough only near it */
		if (far > 2e-4f)
		{
			s += MAX (0.6 * far, 1e-4);
			continue;
		}
		if (!(far < 0.0f))
		{
			/* right at the skin: in, or past it */
			s += 5e-5;
			continue;
		}
		s = go_through_body (self, outfit, settings, stuff, rays, n, from, way, &bullet, s, &yaw, &track);
		g_array_append_val (tracks, track);
		s += 1e-3;
		/* out of the skin of where it came out */
		while (s < end && region_at (rays, n, s, &far, NULL) != NULL && far <= 2e-4f)
			s += 1e-3;
	}
	return tracks;
}
