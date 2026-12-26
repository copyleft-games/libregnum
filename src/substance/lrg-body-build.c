/* lrg-body-build.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A mean body has the shares of de Leva 1996.  What somebody weighs more or less than that
 * sits where it was measured to sit when people lose weight.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-body-build.h"

G_DEFINE_BOXED_TYPE (LrgBodyBuild, lrg_body_build, lrg_body_build_copy, lrg_body_build_free)

#define N_SEGMENTS (8u)

/* kg/m2: that of the anatomy and of flesh, 75 kg at 1.76 m */
#define MEAN_BMI (75.0 / (1.76 * 1.76))
/* nobody has less of a part than this share of the mean body's (a guess) */
#define LEAST (0.40)

/* Of one kg more or less, what is in all parts of a kind together.  Men: 19 who lost 14.2 of
 * 102.7 kg, magnetic resonance (Matrangola et al. 2008, PMC2628808, tables 1 and 2: trunk
 * 58.8, thighs 25.8, upper arms 8.2, shanks 5.0, forearms 2.1 of what these five lost).  Head,
 * hands and feet were not measured there: the head by Chambers et al. 2010 (PMC2820296),
 * hands and feet guesses.  Women: heavy and other ones over 65 of Chambers et al., tables 1
 * and 3, both ages together.  Muscle that was trained above: a guess. */
static const struct
{
	gdouble men;
	gdouble women;
	gdouble muscle;
} gains[N_SEGMENTS] = {
	[LRG_BODY_SEGMENT_HEAD] = { 0.030, 0.020, 0.020 },
	[LRG_BODY_SEGMENT_TRUNK] = { 0.565, 0.600, 0.500 },
	[LRG_BODY_SEGMENT_UPPER_ARM] = { 0.079, 0.065, 0.150 },
	[LRG_BODY_SEGMENT_FOREARM] = { 0.020, 0.015, 0.040 },
	[LRG_BODY_SEGMENT_HAND] = { 0.003, 0.003, 0.002 },
	[LRG_BODY_SEGMENT_THIGH] = { 0.248, 0.245, 0.225 },
	[LRG_BODY_SEGMENT_SHANK] = { 0.048, 0.045, 0.058 },
	[LRG_BODY_SEGMENT_FOOT] = { 0.007, 0.007, 0.005 }
};

/* of what the trunk has more: hips, belly, chest.  By this the balance point of a heavy trunk is
 * a few millimetres lower, as it was measured; the three numbers are guesses. */
static const gdouble trunk_gains[2][3] = { { 0.28, 0.44, 0.28 }, { 0.36, 0.38, 0.26 } };

static guint
count_of (LrgBodySegment segment)
{
	return segment == LRG_BODY_SEGMENT_HEAD || segment == LRG_BODY_SEGMENT_TRUNK ? 1u : 2u;
}

LrgBodyBuild *
lrg_body_build_copy (const LrgBodyBuild *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_body_build_free (LrgBodyBuild *self)
{
	g_free (self);
}

gboolean
lrg_body_build_init (LrgBodyBuild *self,
                     gdouble       height,
                     gdouble       mass,
                     gdouble       female)
{
	const gboolean good = isfinite (height) && height >= 0.3 && height <= 3.0 && isfinite (mass) && mass > 1.0 && mass <= 1000.0;

	g_return_val_if_fail (self != NULL, FALSE);
	self->height = good ? height : 1.76;
	self->mass = good ? mass : 75.0;
	self->female = isfinite (female) ? CLAMP (female, 0.0, 1.0) : 0.5;
	self->belly = self->hips = self->shoulders = 1.0;
	self->muscle = 0.0;
	return good;
}

gdouble
lrg_body_build_get_mean_mass (gdouble height)
{
	return isfinite (height) && height > 0.0 ? MEAN_BMI * height * height : 0.0;
}

/* kg without fat of somebody as people are */
static gdouble
fat_free (gdouble height,
          gdouble mass,
          gdouble female)
{
	const gdouble bmi = mass / (height * height);

	return 9270.0 * mass * ((1.0 - female) / (6680.0 + 216.0 * bmi) + female / (8780.0 + 244.0 * bmi));
}

gdouble
lrg_body_build_get_fat_free_mass (const LrgBodyBuild *self)
{
	gdouble mean;
	gdouble lean;

	g_return_val_if_fail (self != NULL, 0.0);
	mean = lrg_body_build_get_mean_mass (self->height);
	lean = fat_free (self->height, self->mass, self->female);
	if (self->mass > mean)
	{
		const gdouble all = fat_free (self->height, mean, self->female) + self->mass - mean;

		lean += CLAMP (self->muscle, 0.0, 1.0) * (all - lean);
	}
	return lean;
}

gdouble
lrg_body_build_get_muscle_mass (const LrgBodyBuild *self)
{
	gdouble mean;

	g_return_val_if_fail (self != NULL, 0.0);
	mean = lrg_body_build_get_mean_mass (self->height);
	if (fabs (self->mass - mean) < 1e-9 * mean)
		return self->mass;
	return mean * lrg_body_build_get_fat_free_mass (self) / fat_free (self->height, mean, self->female);
}

/* the share of what is more or less that all parts of a kind have */
static gdouble
gain_of (const LrgBodyBuild *self,
         LrgBodySegment      segment)
{
	const gdouble own = gains[segment].men * (1.0 - self->female) + gains[segment].women * self->female;
	gdouble       where = 1.0;

	switch (segment)
	{
	case LRG_BODY_SEGMENT_TRUNK:
		where = self->belly;
		break;
	case LRG_BODY_SEGMENT_THIGH:
	case LRG_BODY_SEGMENT_SHANK:
		where = self->hips;
		break;
	case LRG_BODY_SEGMENT_HEAD:
	case LRG_BODY_SEGMENT_UPPER_ARM:
	case LRG_BODY_SEGMENT_FOREARM:
		where = self->shoulders;
		break;
	case LRG_BODY_SEGMENT_HAND:
	case LRG_BODY_SEGMENT_FOOT:
	default:
		break;
	}
	return MAX (where, 0.0) * (own + CLAMP (self->muscle, 0.0, 1.0) * (gains[segment].muscle - own));
}

static gdouble
mean_segment (const LrgBodyBuild *self,
              LrgBodySegment      segment)
{
	return lrg_body_build_get_mean_mass (self->height) * lrg_body_segment_get_share (segment, self->female);
}

/* kg of one of each */
static void
weigh (const LrgBodyBuild *self,
       gdouble            *out)
{
	const gdouble more = self->mass - lrg_body_build_get_mean_mass (self->height);
	gdouble       all = 0.0;
	gdouble       sum = 0.0;
	guint         i;

	for (i = 0; i < N_SEGMENTS; i++)
		all += gain_of (self, (LrgBodySegment) i);
	for (i = 0; i < N_SEGMENTS; i++)
	{
		const LrgBodySegment segment = (LrgBodySegment) i;
		const gdouble        mean = mean_segment (self, segment);

		out[i] = fabs (more) < 1e-9 * self->mass ? mean
		                                         : MAX (mean + (all > 0.0 ? more * gain_of (self, segment) / all : 0.0) / count_of (segment), LEAST * mean);
		sum += out[i] * count_of (segment);
	}
	/* the table's digits, and who is so thin that a part is at its least */
	for (i = 0; i < N_SEGMENTS && fabs (more) >= 1e-9 * self->mass; i++)
		out[i] *= self->mass / sum;
}

gdouble
lrg_body_build_get_segment_mass (const LrgBodyBuild *self,
                                 LrgBodySegment      segment)
{
	gdouble all[N_SEGMENTS];

	g_return_val_if_fail (self != NULL && (guint) segment < N_SEGMENTS, 0.0);
	weigh (self, all);
	return all[segment];
}

gdouble
lrg_body_build_get_thickness (const LrgBodyBuild *self,
                              LrgBodySegment      segment)
{
	g_return_val_if_fail (self != NULL && (guint) segment < N_SEGMENTS, 1.0);
	/* as long as it was, and about as dense */
	return sqrt (lrg_body_build_get_segment_mass (self, segment) / mean_segment (self, segment));
}

gboolean
lrg_physics_asset_set_person_build (LrgPhysicsAsset    *self,
                                    const LrgBodyBuild *build)
{
	const guint          n = LRG_IS_PHYSICS_ASSET (self) ? lrg_physics_asset_get_part_count (self) : 0;
	g_autofree gdouble  *mean = NULL;
	gdouble              all[N_SEGMENTS];
	gdouble              trunk[3] = { 0.0, 0.0, 0.0 };
	gdouble              whole = 0.0;
	guint                first = G_MAXUINT;
	guint                last = 0;
	guint                i;
	guint                k;

	g_return_val_if_fail (LRG_IS_PHYSICS_ASSET (self) && build != NULL, FALSE);
	if (fabs (build->mass - lrg_body_build_get_mean_mass (build->height)) < 1e-9 * build->mass)
		return lrg_physics_asset_set_person_mass (self, build->mass, build->female);
	if (!lrg_physics_asset_set_person_mass (self, lrg_body_build_get_mean_mass (build->height), build->female))
		return FALSE;
	weigh (build, all);
	mean = g_new (gdouble, n);
	for (i = 0; i < n; i++)
	{
		const LrgPhysicsAssetPart *part = lrg_physics_asset_get_part (self, i);
		LrgBodySegment             segment = LRG_BODY_SEGMENT_TRUNK;

		mean[i] = part->mass;
		(void) lrg_body_segment_from_bone (part->bone, &segment);
		if (segment == LRG_BODY_SEGMENT_TRUNK)
		{
			first = MIN (first, i);
			last = i;
		}
	}
	/* the lowest part of the trunk is the hips, the highest the chest, what is between is belly */
	for (k = 0; k < 3; k++)
		trunk[k] = trunk_gains[0][k] * (1.0 - build->female) + trunk_gains[1][k] * build->female;
	{
		const gdouble up = CLAMP (build->muscle, 0.0, 1.0);

		/* muscle of the trunk is at chest and shoulders (a guess) */
		trunk[0] += up * (0.15 - trunk[0]);
		trunk[1] += up * (0.20 - trunk[1]);
		trunk[2] += up * (0.65 - trunk[2]);
		trunk[1] *= MAX (build->belly, 0.0);
		trunk[2] *= MAX (build->shoulders, 0.0);
	}
	{
		gdouble between = 0.0;
		gdouble sum;

		for (i = first; first != G_MAXUINT && i <= last; i++)
		{
			LrgBodySegment segment = LRG_BODY_SEGMENT_HEAD;

			(void) lrg_body_segment_from_bone (lrg_physics_asset_get_part (self, i)->bone, &segment);
			if (segment == LRG_BODY_SEGMENT_TRUNK && i != first && i != last)
				between += mean[i];
		}
		if (!(between > 0.0))
			trunk[1] = 0.0;
		if (first == last)
			trunk[2] = 0.0;
		sum = trunk[0] + trunk[1] + trunk[2];
		for (i = 0; i < n; i++)
		{
			g_autoptr(LrgPhysicsAssetPart) part = lrg_physics_asset_part_copy (lrg_physics_asset_get_part (self, i));
			LrgBodySegment                 segment = LRG_BODY_SEGMENT_TRUNK;
			gdouble                        thick;

			(void) lrg_body_segment_from_bone (part->bone, &segment);
			if (segment == LRG_BODY_SEGMENT_TRUNK)
			{
				const gdouble more = all[segment] - mean_segment (build, segment);
				const gdouble share = !(sum > 0.0) ? mean[i] / mean_segment (build, segment)
				                      : i == first ? trunk[0] / sum : i == last ? trunk[2] / sum : trunk[1] / sum * mean[i] / between;

				part->mass = (gfloat) MAX (mean[i] + more * share, 0.3 * mean[i]);
			}
			else
				part->mass = (gfloat) (mean[i] * all[segment] / mean_segment (build, segment));
			thick = sqrt (part->mass / mean[i]);
			if (part->shape == LRG_PHYSICS_ASSET_SHAPE_BOX && segment == LRG_BODY_SEGMENT_TRUNK)
			{
				/* half of what it is thicker from front to back is moved ahead: a belly hangs
				 * before the spine and not behind it (the half is a guess) */
				const gfloat deep = (gfloat) (part->half_extents[0] * (thick - 1.0));

				part->half_extents[0] += deep;
				part->half_extents[2] *= (gfloat) thick;
				if (i != last || build->muscle < 0.5)
					part->offset[0] += 0.5f * deep;
			}
			else if (part->shape != LRG_PHYSICS_ASSET_SHAPE_BOX)
			{
				/* as long as it was from end to end */
				const gfloat was = part->radius;

				part->radius *= (gfloat) thick;
				if (part->shape == LRG_PHYSICS_ASSET_SHAPE_CAPSULE)
					part->half_height = MAX (part->half_height - 0.5f * (part->radius - was), 0.005f);
			}
			lrg_physics_asset_set_part (self, i, part, NULL);
			whole += part->mass;
		}
	}
	/* what the missing parts would weigh goes to all others */
	for (i = 0; i < n; i++)
	{
		g_autoptr(LrgPhysicsAssetPart) part = lrg_physics_asset_part_copy (lrg_physics_asset_get_part (self, i));

		part->mass = (gfloat) (part->mass * build->mass / whole);
		lrg_physics_asset_set_part (self, i, part, NULL);
	}
	return TRUE;
}
