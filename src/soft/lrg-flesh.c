/* lrg-flesh.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A column of flesh is a layer of thickness H, fast to the bone, free at the skin.  Its
 * lowest swing along the skin is u sin (pi s / 2 H), with the frequency sqrt (G / rho) / 4 H;
 * half of its mass is in that swing, and its momentum is 2 / pi of its mass times the speed
 * of the skin.  Shaken by its bone with a, it follows u'' = - w2 u - c u' - 4 / pi a.  That is
 * all: no number here is fitted to a swing that was measured.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../animation/lrg-rig-private.h"
#include "../physics/lrg-dynamics-private.h"
#include "../substance/lrg-stuff.h"
#include "../substance/lrg-wound-private.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-flesh-private.h"

/* people of 1.76 m and 75 kg, which the anatomy of the engine is */
#define OWN_BMI     (24.2)
/* phase that is told in radians in a step: the swing stays stable and true to some percent */
#define FINE        (0.35f)
#define MOST_PARTS  (24u)
/* a jump of the bones that nobody moves by himself: m */
#define FAR_AWAY    (0.5f)

G_DEFINE_FINAL_TYPE (LrgFlesh, lrg_flesh, G_TYPE_OBJECT)
G_DEFINE_BOXED_TYPE (LrgFleshPad, lrg_flesh_pad, lrg_flesh_pad_copy, lrg_flesh_pad_free)

static const FleshConstant constants[N_FLESH_SETTINGS] = {
	[FLESH_FAT_LOSS] = { "fat-loss", "1", 0.5, "loss factor of fat where its material has none (a guess)" },
	[FLESH_MUSCLE_LOSS] = { "muscle-loss", "1", 0.3, "loss factor of muscle where its material has none (that of the class tissue: a guess)" },
	[FLESH_SWING_LOSS] = { "swing-loss", "1", 0.92, "loss factor of flesh that swings on somebody alive: the power of a calf in running dies away with 60.7 1/s at 10.5 Hz (Behling et al. 2021). More than the tissue alone has: muscles slide on each other" },
	[FLESH_DAMPING] = { "damping", "1", 1.0, "how fast its swings die away, by nature" },
	[FLESH_STIFFNESS] = { "stiffness", "1", 1.0, "how stiff all of it is, by nature" },
	[FLESH_RATE_FROM] = { "rate-from", "Hz", 1.0, "pace at which materials were pressed when their stiffness was measured; faster is stiffer, by a phase that is the same at each pace (Geerligs et al. 2008; the pace is a guess)" },
	[FLESH_STIFFENS] = { "stiffens", "1", 8.0, "how flesh gets harder as it is pressed, the alpha of Ogden: 10 for a thigh (Fougeron et al. 2020), 6.4 for a buttock (Mogale et al. 2023)" },
	[FLESH_TENSED] = { "tensed", "1", 4.3, "times as stiff is a muscle that is as tense as can be: 13.7 by 3.2 kPa (Fougeron et al. 2020)" },
	[FLESH_WALL] = { "belly-wall", "m", 0.012, "how thick the muscles before the bowels are (a guess)" },
	[FLESH_FRICTION] = { "friction", "1", 0.5, "of clothed skin on what it lies on" },
	[FLESH_BULGES] = { "bulges", "1", 1.0, "share of what is pressed away that comes out beside it: flesh is as good as incompressible" },
	[FLESH_CORE] = { "core", "1", 0.65, "share of its thickness flesh can be pressed by before bone bears on the ground (seated people: 0.64, Mogale et al. 2023)" },
	[FLESH_MOST_MASS] = { "most-mass", "1", 0.6, "the most of a part of the body that may swing" },
	[FLESH_SWINGS] = { "swings", "1", 1.0, "how far it swings, by nature; 0: it is pressed and never swings" },
	[FLESH_CUSHIONS] = { "cushions", "1", 1.0, "1: flesh gives between bone and cushion, solved together with the cushion; 0: bones sink in as if there were none" },
	[FLESH_PELVIS] = { "pelvis", "N/m", 312000.0, "how stiff the pelvis is that is pressed from the side: the middle of 201 to 423 N/mm of pelvises alone (told by Fleps et al. 2018, PMC6057661); 0: hard" }
};

const FleshConstant *
_lrg_flesh_get_constants (guint *out_n)
{
	*out_n = N_FLESH_SETTINGS;
	return constants;
}

LrgFleshPad *
lrg_flesh_pad_copy (const LrgFleshPad *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_flesh_pad_free (LrgFleshPad *self)
{
	g_free (self);
}

static gint
find_setting (const gchar *name)
{
	guint i;

	for (i = 0; name != NULL && i < N_FLESH_SETTINGS; i++)
		if (g_str_equal (constants[i].name, name))
			return (gint) i;
	return -1;
}

const gchar * const *
lrg_flesh_list_settings (void)
{
	static const gchar *names[N_FLESH_SETTINGS + 1];
	static gsize        done = 0;

	if (g_once_init_enter (&done))
	{
		guint i;

		for (i = 0; i < N_FLESH_SETTINGS; i++)
			names[i] = constants[i].name;
		g_once_init_leave (&done, 1);
	}
	return names;
}

const gchar *
lrg_flesh_describe_setting (const gchar  *name,
                            const gchar **out_unit,
                            gdouble      *out_real)
{
	const gint i = find_setting (name);

	if (i < 0)
		return NULL;
	if (out_unit != NULL)
		*out_unit = constants[i].unit;
	if (out_real != NULL)
		*out_real = constants[i].real;
	return constants[i].meaning;
}

/* ==========================================================================
 * How thick
 * ========================================================================== */

/* mm of fat, women and men at a BMI of 22, 27.5 and 33: PMC11869708, table 3, where it has
 * the place; else guesses from its neighbours, docs/modules/soft/flesh-research.org */
static const struct
{
	const gchar *place;
	gdouble      women[3];
	gdouble      men[3];
} fats[] = {
	{ "belly", { 17.5, 30.4, 45.0 }, { 12.3, 22.2, 40.0 } },
	{ "thigh", { 15.5, 20.3, 23.7 }, { 6.3, 8.9, 14.0 } },
	{ "hip", { 10.8, 19.9, 24.1 }, { 4.4, 8.7, 14.2 } },
	{ "arm", { 14.5, 19.8, 22.1 }, { 5.9, 8.7, 13.1 } },
	{ "chest", { 5.0, 10.2, 17.6 }, { 5.0, 10.2, 17.6 } },
	{ "calf", { 9.3, 12.2, 14.2 }, { 3.8, 5.3, 8.4 } },
	{ "forearm", { 7.3, 9.9, 11.1 }, { 3.0, 4.4, 6.6 } },
	{ "seat", { 16.2, 29.9, 36.2 }, { 6.6, 13.1, 21.3 } },
	{ "cheek", { 6.8, 8.0, 9.5 }, { 6.2, 7.2, 9.0 } }
};

static gdouble
by_build (const gdouble *at,
          gdouble        bmi)
{
	const gdouble low = at[0] + (at[1] - at[0]) * (bmi - 22.0) / 5.5;
	const gdouble high = at[1] + (at[2] - at[1]) * (bmi - 27.5) / 5.5;

	/* nobody has less than two millimetres */
	return MAX (bmi < 27.5 ? low : high, 2.0) * 0.001;
}

gdouble
lrg_flesh_get_fat_thickness (const gchar *place,
                             gdouble      bmi,
                             gdouble      female)
{
	guint i;

	g_return_val_if_fail (place != NULL, 0.0);
	bmi = isfinite (bmi) ? CLAMP (bmi, 12.0, 60.0) : OWN_BMI;
	female = isfinite (female) ? CLAMP (female, 0.0, 1.0) : 0.5;
	for (i = 0; i < G_N_ELEMENTS (fats); i++)
		if (g_str_equal (fats[i].place, place))
			return by_build (fats[i].women, bmi) * female + by_build (fats[i].men, bmi) * (1.0 - female);
	return 0.0;
}

/* Where there are columns.  Rows go along the volume of the anatomy from @from to @to (below 0
 * and above 1 over its ends), columns round it from @left to @right in degrees from the front
 * towards the left side.  The front of the chest and of the pelvis have none. */
typedef struct
{
	const gchar *region;
	const gchar *place;
	guint        rows;
	guint        columns;
	gfloat       from, to;
	gfloat       left, right;
	gfloat       muscle;        /* m at most */
	guint        held;          /* 1: at its first row, 2: at its last one */
} Field;

static const Field fields[] = {
	{ "belly", "belly", 4, 12, -0.35f, 1.20f, 0.0f, 360.0f, 0.15f, 3 },
	/* 0.94 cm of muscle below the sit bone are what 73 % less leave (Mogale et al. 2023) */
	{ "hip", "seat", 4, 8, -1.6f, 1.0f, 75.0f, 285.0f, 0.035f, 0 },
	{ "chest", "chest", 3, 6, -0.2f, 1.1f, 105.0f, 255.0f, 0.025f, 0 },
	{ "upper-arm", "arm", 4, 6, 0.10f, 0.95f, 0.0f, 360.0f, 0.10f, 3 },
	{ "forearm", "forearm", 3, 6, 0.05f, 0.80f, 0.0f, 360.0f, 0.10f, 3 },
	{ "thigh", "thigh", 5, 8, 0.06f, 0.95f, 0.0f, 360.0f, 0.10f, 3 },
	{ "calf", "calf", 4, 8, 0.02f, 0.85f, 0.0f, 360.0f, 0.10f, 3 }
};

static gfloat
length3 (const gfloat *a)
{
	return sqrtf (a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
}

static void
unit3 (gfloat *a)
{
	const gfloat l = MAX (length3 (a), 1e-9f);

	a[0] /= l;
	a[1] /= l;
	a[2] /= l;
}

static gfloat
apart (const gfloat *a,
       const gfloat *b)
{
	const gfloat d[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] };

	return length3 (d);
}

/* thickest in front of the belly, where it is measured; less at the sides and the back (guess) */
static gdouble
round_the_belly (gfloat angle)
{
	return 0.75 + 0.25 * lrg_det_cos (angle);
}

static void
finish_pad (LrgFlesh    *self,
            FleshPad    *pad,
            const gchar *place,
            gdouble      share,
            gfloat       most,
            gfloat       radius)
{
	const gfloat  way[3] = { -pad->normal[0], -pad->normal[1], -pad->normal[2] };
	const gdouble fat = lrg_flesh_get_fat_thickness (place, self->bmi, self->female) * share;
	const gdouble own = lrg_flesh_get_fat_thickness (place, OWN_BMI, self->female) * share;
	gfloat        lean;

	pad->fat = (gfloat) fat;
	pad->swell = (gfloat) (fat - own);
	/* bones stay where they are, and fat goes on outside of what the anatomy has */
	lean = _lrg_anatomy_get_way_to_bone (self->anatomy, pad->rest, way, most + (gfloat) own) - (gfloat) own;
	pad->muscle = MAX (lean, 0.003f);
	pad->taper = CLAMP (1.0f - 0.5f * (pad->fat + pad->muscle) / (radius + pad->swell), 0.4f, 1.0f);
	/* and the skin is outside of that */
	pad->rest[0] += pad->swell * pad->normal[0];
	pad->rest[1] += pad->swell * pad->normal[1];
	pad->rest[2] += pad->swell * pad->normal[2];
}

static void
add_region (LrgFlesh    *self,
            GArray      *pads,
            const Field *field,
            const gchar *side)
{
	g_autofree gchar *name = g_strconcat (field->region, side, NULL);
	const guint       first = pads->len;
	const gboolean    closed = field->right - field->left >= 359.0f;
	const gboolean    trunk = *side == '\0';
	const gfloat      step = (field->right - field->left) / (gfloat) (closed ? field->columns : field->columns - 1u) * (gfloat) G_PI / 180.0f;
	gfloat            from[3], to[3], radii[2], flat, skin, fat, along[3], ahead[3] = { 1.0f, 0.0f, 0.0f }, aside[3], length, d;
	FleshRegion       region;
	gint              bone;
	gint             *at;
	guint             row, column, k;

	if (!_lrg_anatomy_get_region (self->anatomy, name, from, to, radii, &flat, &skin, &fat, &bone) || bone < 0)
		return;
	for (k = 0; k < 3; k++)
		along[k] = to[k] - from[k];
	length = length3 (along);
	unit3 (along);
	d = along[0];
	for (k = 0; k < 3; k++)
		ahead[k] -= d * along[k];
	unit3 (ahead);
	aside[0] = along[1] * ahead[2] - along[2] * ahead[1];
	aside[1] = along[2] * ahead[0] - along[0] * ahead[2];
	aside[2] = along[0] * ahead[1] - along[1] * ahead[0];

	at = g_new (gint, field->rows * field->columns);
	for (row = 0; row < field->rows; row++)
		for (column = 0; column < field->columns; column++)
		{
			const gfloat angle = field->left * (gfloat) G_PI / 180.0f + step * (gfloat) column;
			const gfloat s = field->from + (field->to - field->from) * ((gfloat) row + 0.5f) / (gfloat) field->rows;
			const gfloat c = (gfloat) lrg_det_cos (angle), n = (gfloat) lrg_det_sin (angle);
			gfloat       r = radii[0] + (radii[1] - radii[0]) * CLAMP (s, 0.0f, 1.0f);
			gfloat       over = 0.0f, turn = 1.0f, up = 0.0f;
			FleshPad     pad;

			at[row * field->columns + column] = FLESH_NO_PAD;
			memset (&pad, 0, sizeof pad);
			/* below the pelvis it is round */
			if (s < 0.0f && g_str_equal (field->region, "hip"))
			{
				const gfloat tilt = MIN (-s * length / (0.75f * r), 1.1f);

				turn = (gfloat) lrg_det_cos (tilt);
				up = -(gfloat) lrg_det_sin (tilt);
				over = up * r;
			}
			else
				over = s * length;
			for (k = 0; k < 3; k++)
			{
				pad.rest[k] = from[k] + along[k] * over + turn * r * (c * flat * ahead[k] + n * aside[k]);
				pad.normal[k] = turn * (c / flat * ahead[k] + n * aside[k]) + up * along[k];
			}
			unit3 (pad.normal);
			/* the insides of the thighs, where one leg lies against the other */
			if (g_str_equal (field->region, "thigh") && row < 2 && pad.normal[2] * from[2] < 0.35f * fabsf (from[2]) * -1.0f)
				continue;
			pad.region = self->regions->len;
			pad.bone = bone;
			pad.part = -1;
			finish_pad (self, &pad, field->place, trunk && g_str_equal (field->region, "belly") ? round_the_belly (angle) : 1.0,
			            /* past the middle of a limb, or of the belly, it is that of the other side */
			            MIN (field->muscle, trunk ? r * sqrtf (flat * flat * c * c + n * n) : r), r * sqrtf (flat));
			if (g_str_equal (field->region, "belly"))
			{
				/* behind the wall come the bowels, but not at the back */
				const gfloat wall = (gfloat) self->settings[FLESH_WALL];

				if (c > -0.5f && pad.muscle > wall)
				{
					pad.deep = pad.muscle - wall;
					pad.muscle = wall;
				}
			}
			at[row * field->columns + column] = (gint) pads->len;
			g_array_append_val (pads, pad);
		}
	/* who is beside whom, and how much skin each has */
	for (row = 0; row < field->rows; row++)
		for (column = 0; column < field->columns; column++)
		{
			const gint me = at[row * field->columns + column];
			const gint across[2] = { closed ? (gint) ((column + field->columns - 1u) % field->columns) : (gint) column - 1,
				                     closed ? (gint) ((column + 1u) % field->columns) : column + 1u < field->columns ? (gint) column + 1 : -1 };
			FleshPad  *pad;
			gfloat     size[2] = { 0.0f, 0.0f };
			guint      seen[2] = { 0, 0 };
			guint      j;

			if (me < 0)
				continue;
			pad = &g_array_index (pads, FleshPad, me);
			for (j = 0; j < 4; j++)
			{
				const gint r = j < 2 ? (gint) row : (gint) row + (j == 2 ? -1 : 1);
				const gint q = j < 2 ? across[j] : (gint) column;
				const gint other = r < 0 || r >= (gint) field->rows || q < 0 ? FLESH_NO_PAD : at[(guint) r * field->columns + (guint) q];

				pad->next[j] = other;
				if (other >= 0)
				{
					size[j / 2u] += apart (pad->rest, g_array_index (pads, FleshPad, other).rest);
					seen[j / 2u]++;
				}
			}
			size[0] = seen[0] > 0 ? size[0] / (gfloat) seen[0] : 0.05f;
			size[1] = seen[1] > 0 ? size[1] / (gfloat) seen[1] : 0.05f;
			pad->area = size[0] * size[1];
			for (j = 0; j < 4; j++)
				pad->edge[j] = j < 2 ? size[1] / size[0] : size[0] / size[1];
			if ((row == 0 && (field->held & 1u) != 0) || (row + 1u == field->rows && (field->held & 2u) != 0))
				pad->fixed = 2.0f * size[0] / size[1];
		}
	g_free (at);
	region.name = g_steal_pointer (&name);
	region.bone = bone;
	region.first = first;
	region.n = pads->len - first;
	region.tension = 0.0f;
	region.spacing = 0.05f;
	if (region.n > 0)
	{
		gfloat sum = 0.0f;

		for (k = first; k < pads->len; k++)
			sum += sqrtf (g_array_index (pads, FleshPad, k).area);
		region.spacing = sum / (gfloat) region.n;
	}
	g_array_append_val (self->regions, region);
}

/* A cheek is no part of the anatomy, which has the head as one: five columns round the bone
 * that a smile moves. */
static void
add_cheek (LrgFlesh    *self,
           GArray      *pads,
           const gchar *side)
{
	static const gfloat places[5][2] = { { 0.0f, 0.0f }, { 0.017f, 0.0f }, { -0.017f, 0.0f }, { 0.0f, 0.017f }, { 0.0f, -0.017f } };
	g_autofree gchar   *bone_name = g_strconcat ("cheek", side, NULL);
	const gint          at = lrg_rig_find_bone (self->rig, bone_name);
	const gint          head = lrg_rig_find_bone (self->rig, "head");
	const LrgRigBone   *bones;
	const guint         first = pads->len;
	FleshRegion         region;
	gfloat              size;
	guint               n, i, k;

	if (at < 0 || head < 0)
		return;
	bones = _lrg_rig_get_bones (self->rig, &n);
	size = length3 (bones[at].at) > 0.0f ? bones[at].at[1] / 1.58f : 1.0f;
	for (i = 0; i < 5; i++)
	{
		const gfloat out = bones[at].at[2] < 0.0f ? -1.0f : 1.0f;
		FleshPad     pad;

		memset (&pad, 0, sizeof pad);
		pad.normal[0] = 0.62f;
		pad.normal[1] = -0.05f;
		pad.normal[2] = 0.78f * out;
		unit3 (pad.normal);
		/* a little below and behind that bone, over the teeth */
		pad.rest[0] = bones[at].at[0] - size * (0.010f - 0.78f * places[i][0]);
		pad.rest[1] = bones[at].at[1] - size * (0.014f - places[i][1]);
		pad.rest[2] = bones[at].at[2] + size * out * (0.010f - 0.62f * places[i][0]);
		pad.region = self->regions->len;
		pad.bone = head;
		pad.part = -1;
		pad.area = size * size * 0.017f * 0.017f * (i == 0 ? 1.0f : 1.5f);
		pad.fat = (gfloat) lrg_flesh_get_fat_thickness ("cheek", self->bmi, self->female);
		pad.swell = pad.fat - (gfloat) lrg_flesh_get_fat_thickness ("cheek", OWN_BMI, self->female);
		/* thin muscles and the wall of the mouth: a guess */
		pad.muscle = 0.006f * size;
		pad.taper = 1.0f;
		for (k = 0; k < 4; k++)
		{
			pad.next[k] = i == 0 ? (gint) (first + 1u + k) : k == 0 ? (gint) first : FLESH_NO_PAD;
			pad.edge[k] = 1.0f;
		}
		pad.fixed = i == 0 ? 0.0f : 1.0f;
		g_array_append_val (pads, pad);
	}
	region.name = g_steal_pointer (&bone_name);
	region.bone = head;
	region.first = first;
	region.n = 5;
	region.tension = 0.0f;
	region.spacing = 0.017f * size;
	g_array_append_val (self->regions, region);
}

/* density, shear modulus when it is pressed slowly, loss factor */
static void
read_material (const gchar *name,
               gdouble      density,
               gdouble      stiffness,
               gdouble      loss,
               gdouble     *out)
{
	g_autoptr(LrgStuff) stuff = lrg_stuff_find (name);

	out[0] = density;
	out[1] = stiffness / 3.0;
	out[2] = loss;
	if (stuff == NULL)
		return;
	/* warm, as people are */
	lrg_stuff_set_state (stuff, 310.0, NAN, 0.0);
	out[0] = lrg_stuff_ask_or (stuff, "density", density);
	out[1] = lrg_stuff_ask_or (stuff, "stiffness", stiffness) / 3.0;
	out[2] = lrg_stuff_ask_or (stuff, "damping", loss);
}

/* ==========================================================================
 * How stiff
 * ========================================================================== */

static void
work_out (LrgFlesh *self)
{
	const gdouble *set = self->settings;
	guint i, k;

	read_material ("fat", 911.0, 3250.0, set[FLESH_FAT_LOSS], self->fat);
	read_material ("muscle", 1090.0, 7000.0, set[FLESH_MUSCLE_LOSS], self->lean);
	read_material ("liver", 1079.0, 4100.0, set[FLESH_MUSCLE_LOSS], self->bowels);
	for (i = 0; i < self->n; i++)
	{
		FleshPad      *pad = &self->pads[i];
		const gdouble  tension = g_array_index (self->regions, FleshRegion, pad->region).tension;
		const gdouble  tense = 1.0 + (set[FLESH_TENSED] - 1.0) * tension;
		/* one behind the other: each gives by its own softness; bowels are held together by
		 * the wall before them, and are as firm as that is tense (a guess) */
		const gdouble  h[3] = { pad->fat, pad->muscle, pad->deep };
		const gdouble  g[3] = { self->fat[1], self->lean[1] * tense, self->bowels[1] * tense };
		const gdouble  loss[3] = { self->fat[2], self->lean[2], self->bowels[2] };
		const gdouble  heavy = pad->fat * self->fat[0] + pad->muscle * self->lean[0] + pad->deep * self->bowels[0];
		gdouble        soft = 0.0, lost = 0.0, power, f;

		pad->high = pad->fat + pad->muscle + pad->deep;
		for (k = 0; k < 3; k++)
		{
			soft += h[k] / g[k];
			lost += h[k] / g[k] * loss[k];
		}
		pad->mu = (gfloat) (set[FLESH_STIFFNESS] * pad->high / soft);
		pad->loss = (gfloat) (lost / soft);
		pad->column = (gfloat) (heavy * pad->area * pad->taper);
		pad->mass = 0.5f * pad->column;
		pad->carried = pad->column * (gfloat) (2.0 / G_PI);
		/* f = sqrt (G / rho) / 4 H with G = mu (f / f0)^p, solved for f */
		power = 2.0 / G_PI * lrg_det_atan (pad->loss);
		f = sqrt (pad->mu / (heavy / pad->high)) / (4.0 * pad->high);
		f = lrg_det_pow (f * lrg_det_pow (set[FLESH_RATE_FROM], -0.5 * power), 1.0 / (1.0 - 0.5 * power));
		pad->shear = (gfloat) (pad->mu * MAX (lrg_det_pow (f / set[FLESH_RATE_FROM], power), 1.0));
		pad->k_along = (gfloat) (pad->shear * pad->area * pad->taper * G_PI * G_PI / (8.0 * pad->high));
		/* pressed or drawn out, what does not change its volume is three times as stiff */
		pad->k_across = 3.0f * pad->k_along;
		pad->frequency = (gfloat) (sqrt (pad->k_along / pad->mass) / (2.0 * G_PI));
		if (pad->fixed > 0.0f || pad->next[0] >= 0)
		{
			/* with neighbours that stand still at the ends of the limb */
			const gdouble more = 0.5 * pad->shear * pad->high * pad->taper * pad->fixed;

			pad->frequency = (gfloat) (sqrt ((pad->k_along + more) / pad->mass) / (2.0 * G_PI));
		}
		pad->c = (gfloat) (set[FLESH_DAMPING] * set[FLESH_SWING_LOSS] * 2.0 * G_PI * pad->frequency * pad->mass);
	}
	/* never more than its part of the body has, nor, for its turns, than it takes to turn that:
	 * bones hear of it a step later, and would be shaken by what is heavier than they are */
	for (k = 0; k < self->parts->len; k++)
	{
		const FleshPart *part = &g_array_index (self->parts, FleshPart, k);
		const gdouble    mass = lrg_physics_asset_get_part (lrg_ragdoll_get_asset (self->ragdoll), k)->mass;
		const gdouble    turns = MIN (part->inertia[0], MIN (part->inertia[1], part->inertia[2]));
		gdouble          sum = 0.0, round = 0.0, share, turn;

		for (i = 0; i < self->n; i++)
			if (self->pads[i].part == (gint) k)
			{
				const gfloat r = apart (self->pads[i].rest, part->middle);

				sum += self->pads[i].carried;
				round += self->pads[i].carried * r * r / 1.5;
			}
		share = MIN (1.0, set[FLESH_MOST_MASS] * mass / MAX (sum, 1e-9));
		turn = MIN (share, set[FLESH_MOST_MASS] * turns / MAX (round, 1e-9));
		for (i = 0; i < self->n; i++)
			if (self->pads[i].part == (gint) k)
			{
				self->pads[i].turning = self->pads[i].carried * (gfloat) turn;
				self->pads[i].carried *= (gfloat) share;
			}
	}
	self->stale = FALSE;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
region_clear (gpointer data)
{
	g_free (((FleshRegion *) data)->name);
}

static void
presser_clear (gpointer data)
{
	g_clear_object (&((FleshPresser *) data)->shape);
}

static void
lrg_flesh_dispose (GObject *object)
{
	LrgFlesh *self = LRG_FLESH (object);

	_lrg_flesh_leave_parts (self);
	g_clear_object (&self->soft);
	G_OBJECT_CLASS (lrg_flesh_parent_class)->dispose (object);
}

static void
lrg_flesh_finalize (GObject *object)
{
	LrgFlesh *self = LRG_FLESH (object);

	g_clear_object (&self->rig);
	g_clear_object (&self->anatomy);
	g_array_unref (self->regions);
	g_array_unref (self->parts);
	g_array_unref (self->pressers);
	g_array_unref (self->planes);
	g_free (self->pads);
	g_free (self->world);
	G_OBJECT_CLASS (lrg_flesh_parent_class)->finalize (object);
}

static void
lrg_flesh_class_init (LrgFleshClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_flesh_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_flesh_finalize;
}

static void
lrg_flesh_init (LrgFlesh *self)
{
	guint i;

	self->regions = g_array_new (FALSE, FALSE, sizeof (FleshRegion));
	g_array_set_clear_func (self->regions, region_clear);
	self->pressers = g_array_new (FALSE, FALSE, sizeof (FleshPresser));
	g_array_set_clear_func (self->pressers, presser_clear);
	self->parts = g_array_new (FALSE, FALSE, sizeof (FleshPart));
	self->planes = g_array_new (FALSE, FALSE, sizeof (guint));
	for (i = 0; i < N_FLESH_SETTINGS; i++)
		self->settings[i] = constants[i].real;
	self->stale = TRUE;
	self->fresh = TRUE;
}

LrgFlesh *
lrg_flesh_new (LrgRig   *rig,
               gdouble   mass,
               gdouble   female,
               GError  **error)
{
	static const gchar *const sides[2] = { ".L", ".R" };
	LrgFlesh *self;
	GArray   *pads;
	gdouble   height;
	guint     i, k;

	g_return_val_if_fail (LRG_IS_RIG (rig), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	self = g_object_new (LRG_TYPE_FLESH, NULL);
	self->rig = g_object_ref (rig);
	self->anatomy = lrg_anatomy_new ();
	(void) lrg_anatomy_fit (self->anatomy, rig);
	self->n_bones = lrg_rig_get_n_bones (rig);
	self->body_mass = isfinite (mass) && mass > 1.0 ? mass : 75.0;
	self->female = isfinite (female) ? CLAMP (female, 0.0, 1.0) : 0.5;
	height = MAX (lrg_anatomy_get_height (self->anatomy), 0.2);
	self->bmi = CLAMP (self->body_mass / (height * height), 12.0, 60.0);
	pads = g_array_new (FALSE, FALSE, sizeof (FleshPad));
	for (i = 0; i < G_N_ELEMENTS (fields); i++)
	{
		if (i < 3)
			add_region (self, pads, &fields[i], "");
		else
			for (k = 0; k < 2; k++)
				add_region (self, pads, &fields[i], sides[k]);
	}
	for (k = 0; k < 2; k++)
		add_cheek (self, pads, sides[k]);
	self->n = pads->len;
	self->pads = (FleshPad *) (gpointer) g_array_free (pads, FALSE);
	if (self->n < 40)
	{
		g_set_error (error, LRG_RAGDOLL_ERROR, LRG_RAGDOLL_ERROR_SKELETON, "\"%s\" has not the bones of a person that flesh could sit on", lrg_rig_get_name (rig));
		g_object_unref (self);
		return NULL;
	}
	self->world = g_new0 (gfloat, 16 * self->n_bones);
	work_out (self);
	return self;
}

/* ==========================================================================
 * Told and asked
 * ========================================================================== */

gboolean
lrg_flesh_set_setting (LrgFlesh    *self,
                       const gchar *name,
                       gdouble      value)
{
	const gint i = find_setting (name);

	g_return_val_if_fail (LRG_IS_FLESH (self), FALSE);
	if (i < 0 || !isfinite (value))
		return FALSE;
	value = MAX (value, i == FLESH_RATE_FROM || i == FLESH_STIFFNESS || i == FLESH_STIFFENS ? 0.01 : 0.0);
	if (i == FLESH_CORE)
		value = MIN (value, 0.9);
	if (self->settings[i] != value)
	{
		self->settings[i] = value;
		self->stale = TRUE;
	}
	return TRUE;
}

gdouble
lrg_flesh_get_setting (LrgFlesh    *self,
                       const gchar *name)
{
	const gint i = find_setting (name);

	g_return_val_if_fail (LRG_IS_FLESH (self), NAN);
	return i >= 0 ? self->settings[i] : NAN;
}

void
lrg_flesh_set_tension (LrgFlesh    *self,
                       const gchar *region,
                       gdouble      tension)
{
	guint i;

	g_return_if_fail (LRG_IS_FLESH (self));
	tension = isfinite (tension) ? CLAMP (tension, 0.0, 1.0) : 0.0;
	for (i = 0; i < self->regions->len; i++)
	{
		FleshRegion *it = &g_array_index (self->regions, FleshRegion, i);

		if (region != NULL && !g_pattern_match_simple (region, it->name))
			continue;
		/* a hundredth of it is not to be seen, and costs as much as a large change */
		if (fabs (it->tension - tension) < 0.01 && tension > 0.0 && tension < 1.0)
			continue;
		if (it->tension != (gfloat) tension)
		{
			it->tension = (gfloat) tension;
			self->stale = TRUE;
		}
	}
}

guint
lrg_flesh_get_n_pads (LrgFlesh *self)
{
	g_return_val_if_fail (LRG_IS_FLESH (self), 0);
	return self->n;
}

gboolean
lrg_flesh_get_pad (LrgFlesh    *self,
                   guint        pad,
                   LrgFleshPad *out_pad)
{
	const FleshPad *it;

	g_return_val_if_fail (LRG_IS_FLESH (self), FALSE);
	g_return_val_if_fail (out_pad != NULL, FALSE);
	if (pad >= self->n)
		return FALSE;
	if (self->stale)
		work_out (self);
	it = &self->pads[pad];
	out_pad->region = g_array_index (self->regions, FleshRegion, it->region).name;
	out_pad->bone = (guint) it->bone;
	memcpy (out_pad->rest, it->rest, sizeof it->rest);
	memcpy (out_pad->normal, it->normal, sizeof it->normal);
	out_pad->fat = it->fat;
	out_pad->muscle = it->muscle + it->deep;
	out_pad->area = it->area;
	out_pad->mass = it->column;
	out_pad->frequency = it->frequency;
	out_pad->dies = it->c / (2.0f * it->mass);
	memcpy (out_pad->moved, it->u, sizeof it->u);
	out_pad->pressed = CLAMP (it->touches ? 1.0f - it->left
	                          : -(it->u[0] * it->normal[0] + it->u[1] * it->normal[1] + it->u[2] * it->normal[2]) / it->high, 0.0f, 1.0f);
	out_pad->force = it->force;
	out_pad->touches = it->touches;
	return TRUE;
}

gboolean
lrg_flesh_get_pad_position (LrgFlesh *self,
                            guint     pad,
                            gfloat   *out_position)
{
	const FleshPad *it;
	const gfloat   *m;
	guint           k;

	g_return_val_if_fail (LRG_IS_FLESH (self), FALSE);
	g_return_val_if_fail (out_position != NULL, FALSE);
	if (pad >= self->n)
		return FALSE;
	it = &self->pads[pad];
	m = self->world + 16 * it->bone;
	for (k = 0; k < 3; k++)
		out_position[k] = it->last[k] + m[k] * it->u[0] + m[4 + k] * it->u[1] + m[8 + k] * it->u[2];
	return TRUE;
}

guint
lrg_flesh_find_pad (LrgFlesh     *self,
                    const gfloat *rest)
{
	gfloat least = G_MAXFLOAT;
	guint  best = 0;
	guint  i;

	g_return_val_if_fail (LRG_IS_FLESH (self), 0);
	g_return_val_if_fail (rest != NULL, 0);
	for (i = 0; i < self->n; i++)
	{
		const gfloat d = apart (rest, self->pads[i].rest);

		if (d < least)
		{
			least = d;
			best = i;
		}
	}
	return best;
}

gdouble
lrg_flesh_get_mass (LrgFlesh *self)
{
	gdouble sum = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_FLESH (self), 0.0);
	for (i = 0; i < self->n; i++)
		sum += self->pads[i].column;
	return sum;
}

void
lrg_flesh_set_soft_world (LrgFlesh     *self,
                          LrgSoftWorld *world)
{
	g_return_if_fail (LRG_IS_FLESH (self));
	g_return_if_fail (world == NULL || LRG_IS_SOFT_WORLD (world));
	if (self->soft == world)
		return;
	_lrg_flesh_cover_parts (self, FALSE);
	g_set_object (&self->soft, world);
	_lrg_flesh_cover_parts (self, TRUE);
}

void
lrg_flesh_settle (LrgFlesh *self)
{
	guint i;

	g_return_if_fail (LRG_IS_FLESH (self));
	for (i = 0; i < self->n; i++)
	{
		FleshPad *pad = &self->pads[i];

		memset (pad->u, 0, sizeof pad->u);
		memset (pad->v, 0, sizeof pad->v);
		memset (pad->lag, 0, sizeof pad->lag);
		pad->bulge = pad->force = 0.0f;
		pad->touches = FALSE;
		pad->by = 0;
	}
	self->fresh = TRUE;
}

gboolean
lrg_flesh_is_quiet (LrgFlesh *self)
{
	guint i;

	g_return_val_if_fail (LRG_IS_FLESH (self), TRUE);
	for (i = 0; i < self->n; i++)
		if (self->pads[i].touches || length3 (self->pads[i].v) > 0.002f || length3 (self->pads[i].u) > 0.0001f)
			return FALSE;
	return TRUE;
}

void
lrg_flesh_hit (LrgFlesh     *self,
               const gfloat *at,
               const gfloat *impulse)
{
	FleshPad *pad;
	guint     k;

	g_return_if_fail (LRG_IS_FLESH (self));
	g_return_if_fail (at != NULL && impulse != NULL);
	if (!(length3 (impulse) < 1e4f))
		return;
	pad = &self->pads[lrg_flesh_find_pad (self, at)];
	/* so that the momentum is what was given; what is too much for one comes back as a wave */
	for (k = 0; k < 3; k++)
		pad->v[k] += CLAMP (impulse[k] / pad->carried, -20.0f, 20.0f);
}

/* ==== pressers ==== */

static FleshPresser *
find_presser (LrgFlesh *self,
              guint     number)
{
	guint i;

	for (i = 0; i < self->pressers->len; i++)
		if (g_array_index (self->pressers, FleshPresser, i).number == number)
			return &g_array_index (self->pressers, FleshPresser, i);
	return NULL;
}

guint
lrg_flesh_add_presser (LrgFlesh        *self,
                       LrgPhysicsShape *shape,
                       const gfloat    *matrix)
{
	FleshPresser it;

	g_return_val_if_fail (LRG_IS_FLESH (self), 0);
	g_return_val_if_fail (LRG_IS_PHYSICS_SHAPE (shape) && matrix != NULL, 0);
	memset (&it, 0, sizeof it);
	it.number = ++self->numbers;
	it.shape = g_object_ref (shape);
	memcpy (it.m, matrix, sizeof it.m);
	memcpy (it.before, matrix, sizeof it.before);
	g_array_append_val (self->pressers, it);
	return it.number;
}

gboolean
lrg_flesh_move_presser (LrgFlesh     *self,
                        guint         presser,
                        const gfloat *matrix)
{
	FleshPresser *it;

	g_return_val_if_fail (LRG_IS_FLESH (self) && matrix != NULL, FALSE);
	it = find_presser (self, presser);
	if (it == NULL)
		return FALSE;
	memcpy (it->m, matrix, sizeof it->m);
	return TRUE;
}

gboolean
lrg_flesh_get_presser_push (LrgFlesh *self,
                            guint     presser,
                            gfloat   *out_push)
{
	const FleshPresser *it;

	g_return_val_if_fail (LRG_IS_FLESH (self) && out_push != NULL, FALSE);
	it = find_presser (self, presser);
	if (it == NULL)
		return FALSE;
	memcpy (out_push, it->push, sizeof it->push);
	return TRUE;
}

gboolean
lrg_flesh_remove_presser (LrgFlesh *self,
                          guint     presser)
{
	FleshPresser *it;

	g_return_val_if_fail (LRG_IS_FLESH (self), FALSE);
	it = find_presser (self, presser);
	if (it == NULL)
		return FALSE;
	g_array_remove_index (self->pressers, (guint) (it - (FleshPresser *) (gpointer) self->pressers->data));
	return TRUE;
}

/* ==========================================================================
 * A step
 * ========================================================================== */

/* what is pressed away comes out beside it: volumes go from column to column until they find
 * one that is free */
static void
push_aside (LrgFlesh *self)
{
	const gfloat       share = (gfloat) self->settings[FLESH_BULGES];
	g_autofree gfloat *has = NULL;
	g_autofree gfloat *gets = NULL;
	guint              i, j, round;
	gboolean           any = FALSE;

	for (i = 0; i < self->n && !any; i++)
		any = self->pads[i].touches;
	if (!any || share <= 0.0f)
	{
		for (i = 0; i < self->n; i++)
			self->pads[i].bulge = 0.0f;
		return;
	}
	has = g_new0 (gfloat, self->n);
	gets = g_new0 (gfloat, self->n);
	for (i = 0; i < self->n; i++)
	{
		FleshPad *pad = &self->pads[i];

		pad->bulge = 0.0f;
		if (pad->touches)
			has[i] = share * pad->area * pad->taper * MAX (1.0f - pad->left, 0.0f) * pad->high;
	}
	for (round = 0; round < 6; round++)
	{
		memset (gets, 0, self->n * sizeof *gets);
		for (i = 0; i < self->n; i++)
		{
			FleshPad *pad = &self->pads[i];
			gfloat    gives = has[i];
			guint     n = 0;

			if (gives <= 0.0f)
				continue;
			for (j = 0; j < 4; j++)
				n += pad->next[j] >= 0;
			if (!pad->touches)
			{
				const gfloat keeps = round == 5 || n == 0 ? gives : 0.5f * gives;

				pad->bulge += keeps / pad->area;
				gives -= keeps;
			}
			for (j = 0; j < 4 && n > 0; j++)
				if (pad->next[j] >= 0)
					gets[pad->next[j]] += gives / (gfloat) n;
		}
		memcpy (has, gets, self->n * sizeof *gets);
	}
	for (i = 0; i < self->n; i++)
		self->pads[i].bulge = MIN (self->pads[i].bulge, 0.4f * self->pads[i].high);
}

/* The swing of all that is free, @dt s of it. */
static void
swing (LrgFlesh     *self,
       const gfloat *shake,
       gfloat        dt)
{
	g_autofree gfloat *pull = g_new (gfloat, 3 * self->n);
	gfloat             fastest = 1.0f;
	gfloat             step;
	guint              parts, i, j, k, s;

	for (i = 0; i < self->n; i++)
	{
		const FleshPad *pad = &self->pads[i];
		const gfloat    side = 0.5f * pad->shear * pad->high * pad->taper;
		gfloat          stiff = pad->k_across + side * pad->fixed;

		for (j = 0; j < 4; j++)
			if (pad->next[j] >= 0)
				stiff += 2.0f * side * pad->edge[j];
		fastest = MAX (fastest, stiff / pad->mass);
	}
	parts = CLAMP ((guint) ceilf (dt * sqrtf (fastest) / FINE), 1u, MOST_PARTS);
	step = dt / (gfloat) parts;
	for (s = 0; s < parts; s++)
	{
		for (i = 0; i < self->n; i++)
		{
			const FleshPad *pad = &self->pads[i];
			const gfloat    side = 0.5f * pad->shear * pad->high * pad->taper;
			gfloat          d[3], along, size;

			for (k = 0; k < 3; k++)
				d[k] = pad->u[k] - pad->bulge * pad->normal[k];
			along = d[0] * pad->normal[0] + d[1] * pad->normal[1] + d[2] * pad->normal[2];
			/* far out it gets stiffer: skin and fibres are drawn straight */
			size = length3 (d) / (0.5f * pad->high);
			size = 1.0f + size * size;
			for (k = 0; k < 3; k++)
				pull[3 * i + k] = -size * (pad->k_along * d[k] + (pad->k_across - pad->k_along) * along * pad->normal[k]) - side * pad->fixed * pad->u[k];
			for (j = 0; j < 4; j++)
				if (pad->next[j] >= 0)
				{
					const FleshPad *other = &self->pads[pad->next[j]];
					/* the same from both sides, so that nothing comes from nowhere */
					const gfloat    both = 0.25f * (pad->shear * pad->high * pad->taper * pad->edge[j] + other->shear * other->high * other->taper * other->edge[j ^ 1u]);

					for (k = 0; k < 3; k++)
						pull[3 * i + k] += both * (other->u[k] - pad->u[k]);
				}
		}
		for (i = 0; i < self->n; i++)
		{
			FleshPad    *pad = &self->pads[i];
			/* stable at any size of what draws it back when it is far out */
			const gfloat brake = 1.0f / (1.0f + step * pad->c / pad->mass);

			if (pad->touches)
				continue;
			for (k = 0; k < 3; k++)
			{
				pad->v[k] = (pad->v[k] + step * (pull[3 * i + k] / pad->mass + shake[3 * i + k])) * brake;
				pad->u[k] += step * pad->v[k];
			}
			{
				const gfloat far = length3 (pad->u) / (0.9f * pad->high);

				if (far > 1.0f)
					for (k = 0; k < 3; k++)
					{
						pad->u[k] /= far;
						pad->v[k] *= 0.5f;
					}
			}
		}
	}
}

void
lrg_flesh_step (LrgFlesh         *self,
                const gfloat     *palette,
                guint             n_bones,
                LrgDynamicsWorld *world,
                gdouble           dt)
{
	g_autofree gfloat *shake = NULL;
	gfloat             gravity[3] = { 0.0f, -9.81f, 0.0f };
	gboolean           jumped = FALSE;
	guint              i, k;

	g_return_if_fail (LRG_IS_FLESH (self));
	g_return_if_fail (world == NULL || LRG_IS_DYNAMICS_WORLD (world));
	g_return_if_fail (palette != NULL || self->ragdoll != NULL);
	if (!(dt > 0.0) || !isfinite (dt))
		return;
	dt = MIN (dt, 0.1);
	if (self->stale)
		work_out (self);
	if (self->ragdoll != NULL)
	{
		world = lrg_ragdoll_get_world (self->ragdoll);
		if (world == NULL)
			return;
		_lrg_flesh_read_parts (self);
	}
	else
		memcpy (self->world, palette, 16 * MIN (n_bones, self->n_bones) * sizeof (gfloat));
	if (world != NULL)
		lrg_dyn_world_get_gravity (world, gravity);

	/* how the bones move */
	shake = g_new (gfloat, 3 * self->n);
	for (i = 0; i < self->n; i++)
	{
		FleshPad     *pad = &self->pads[i];
		const gfloat *m = self->world + 16 * pad->bone;
		gfloat        at[3], v[3], a[3];

		for (k = 0; k < 3; k++)
		{
			at[k] = m[k] * pad->rest[0] + m[4 + k] * pad->rest[1] + m[8 + k] * pad->rest[2] + m[12 + k];
			v[k] = (at[k] - pad->last[k]) / (gfloat) dt;
			a[k] = (v[k] - pad->last_v[k]) / (gfloat) dt;
		}
		if (self->fresh || apart (at, pad->last) > FAR_AWAY)
		{
			jumped = TRUE;
			memset (v, 0, sizeof v);
			memset (a, 0, sizeof a);
		}
		else if (length3 (a) > 2000.0f)
			for (k = 0; k < 3; k++)
				a[k] *= 2000.0f / length3 (a);
		memcpy (pad->last, at, sizeof at);
		memcpy (pad->last_v, v, sizeof v);
		/* the body was made standing: its shape has the weight of its flesh in it, hanging
		 * down; what counts is how that differs now */
		for (k = 0; k < 3; k++)
			a[k] = gravity[k] - a[k];
		for (k = 0; k < 3; k++)
			shake[3 * i + k] = (gfloat) (4.0 / G_PI * self->settings[FLESH_SWINGS])
			                   * (m[4 * k] * a[0] + m[4 * k + 1] * a[1] + m[4 * k + 2] * a[2] + (k == 1 ? 9.81f : 0.0f));
	}
	if (jumped)
		for (i = 0; i < self->n; i++)
			memset (self->pads[i].v, 0, sizeof self->pads[i].v);
	push_aside (self);
	if (self->settings[FLESH_SWINGS] > 0.0)
		swing (self, shake, (gfloat) dt);
	else
		for (i = 0; i < self->n; i++)
			for (k = 0; k < 3 && !self->pads[i].touches; k++)
			{
				self->pads[i].u[k] = self->pads[i].bulge * self->pads[i].normal[k];
				self->pads[i].v[k] = 0.0f;
			}
	_lrg_flesh_touch (self, world, (gfloat) dt);
	self->fresh = FALSE;
}

/* ==========================================================================
 * Bytes
 * ========================================================================== */

#define SAVE_MAGIC (0x48534c46u)         /* FLSH */

GBytes *
lrg_flesh_save (LrgFlesh *self)
{
	g_autoptr(LrgStateBuffer) out = lrg_state_buffer_new ();
	guint i, k;

	g_return_val_if_fail (LRG_IS_FLESH (self), NULL);
	lrg_state_buffer_write_uint32 (out, SAVE_MAGIC);
	lrg_state_buffer_write_uint32 (out, 1);
	lrg_state_buffer_write_uint32 (out, self->n);
	lrg_state_buffer_write_boolean (out, self->fresh);
	for (i = 0; i < self->regions->len; i++)
		lrg_state_buffer_write_float (out, g_array_index (self->regions, FleshRegion, i).tension);
	for (i = 0; i < self->n; i++)
	{
		const FleshPad *pad = &self->pads[i];

		lrg_state_buffer_write_boolean (out, pad->touches);
		lrg_state_buffer_write_float (out, pad->bulge);
		for (k = 0; k < 3; k++)
		{
			lrg_state_buffer_write_float (out, pad->u[k]);
			lrg_state_buffer_write_float (out, pad->v[k]);
			lrg_state_buffer_write_float (out, pad->lag[k]);
			lrg_state_buffer_write_float (out, pad->last[k]);
			lrg_state_buffer_write_float (out, pad->last_v[k]);
		}
	}
	return lrg_state_buffer_to_bytes (out);
}

gboolean
lrg_flesh_load (LrgFlesh  *self,
                GBytes    *data,
                GError   **error)
{
	g_autoptr(LrgStateBuffer) in = NULL;
	g_autofree gfloat        *n = NULL;
	g_autofree gboolean      *touches = NULL;
	guint                     regions, i, k;
	gboolean                  fresh = TRUE;
	gboolean                  good;

	g_return_val_if_fail (LRG_IS_FLESH (self), FALSE);
	g_return_val_if_fail (data != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	regions = self->regions->len;
	in = lrg_state_buffer_new_from_bytes (data);
	good = lrg_state_buffer_read_uint32 (in) == SAVE_MAGIC && lrg_state_buffer_read_uint32 (in) == 1 && lrg_state_buffer_read_uint32 (in) == self->n;
	if (good)
	{
		n = g_new (gfloat, regions + 16 * self->n);
		touches = g_new (gboolean, self->n);
		fresh = lrg_state_buffer_read_boolean (in);
		for (i = 0; i < regions; i++)
			n[i] = lrg_state_buffer_read_float (in);
		for (i = 0; i < self->n; i++)
		{
			touches[i] = lrg_state_buffer_read_boolean (in);
			for (k = 0; k < 16; k++)
				n[regions + 16 * i + k] = lrg_state_buffer_read_float (in);
		}
		good = lrg_state_buffer_check (in, NULL) && lrg_state_buffer_get_remaining (in) == 0;
		for (i = 0; good && i < regions + 16 * self->n; i++)
			good = isfinite (n[i]) && fabsf (n[i]) < 1e7f && (i >= regions || (n[i] >= 0.0f && n[i] <= 1.0f));
	}
	if (!good)
	{
		g_set_error (error, LRG_RAGDOLL_ERROR, LRG_RAGDOLL_ERROR_FORMAT, "this is no save of this flesh");
		return FALSE;
	}
	for (i = 0; i < regions; i++)
		g_array_index (self->regions, FleshRegion, i).tension = n[i];
	for (i = 0; i < self->n; i++)
	{
		FleshPad     *pad = &self->pads[i];
		const gfloat *from = n + regions + 16 * i;

		pad->touches = touches[i];
		/* what presses it is found again with the next step */
		pad->by = 0;
		pad->left = 1.0f;
		pad->bulge = from[0];
		for (k = 0; k < 3; k++)
		{
			pad->u[k] = from[1 + 5 * k];
			pad->v[k] = from[2 + 5 * k];
			pad->lag[k] = from[3 + 5 * k];
			pad->last[k] = from[4 + 5 * k];
			pad->last_v[k] = from[5 + 5 * k];
		}
	}
	self->fresh = fresh;
	self->stale = TRUE;
	return TRUE;
}
