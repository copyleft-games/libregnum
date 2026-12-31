/* lrg-sole-marks.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A mark is some numbers; what is seen of it is a decal of the level with a picture of the
 * sole that left it.  There is one picture for each side of a shoe, for all of its marks.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include <graylib.h>

#include "../graphics/lrg-decal.h"
#include "../replay/lrg-state-buffer.h"
#include "../graphics/lrg-gpu-thread-private.h"
#include "../world3d/components/lrg-decal-component.h"
#include "lrg-sole-marks-private.h"

#define DRIES    (90.0)     /* s until a third of the water of a mark is left: thin on a floor; a guess */
#define FAINTEST (0.04)     /* less than that nobody sees */
#define WIDE     (128)      /* texels of a picture along the sole */
#define HIGH     (64)

typedef struct
{
	LrgSoleMark is;
	LrgDecal   *mud;
	LrgDecal   *water;
	gdouble     shown;          /* the water that it was drawn with */
} Mark;

struct _LrgSoleMarks
{
	GArray      *marks;         /* Mark, the oldest first */
	guint        most;
	LrgDecalSet *set;           /* of the level, while they are shown */
	LrgFootwear *shoe;          /* of the pictures */
	GrlTexture  *pictures[2];
};

static void
drop_decals (LrgSoleMarks *self,
             Mark         *mark)
{
	if (self->set != NULL && mark->mud != NULL)
		(void) lrg_decal_set_remove (self->set, mark->mud);
	if (self->set != NULL && mark->water != NULL)
		(void) lrg_decal_set_remove (self->set, mark->water);
	g_clear_object (&mark->mud);
	g_clear_object (&mark->water);
}

static void
drop_first (LrgSoleMarks *self,
            guint         index)
{
	drop_decals (self, &g_array_index (self->marks, Mark, index));
	g_array_remove_index (self->marks, index);
}

LrgSoleMarks *
_lrg_sole_marks_new (guint most)
{
	LrgSoleMarks *self = g_new0 (LrgSoleMarks, 1);

	self->marks = g_array_new (FALSE, TRUE, sizeof (Mark));
	self->most = most;
	return self;
}

void
_lrg_sole_marks_hide (LrgSoleMarks *self)
{
	guint i;

	for (i = 0; i < self->marks->len; i++)
		drop_decals (self, &g_array_index (self->marks, Mark, i));
	g_clear_object (&self->set);
}

void
_lrg_sole_marks_free (LrgSoleMarks *self)
{
	if (self == NULL)
		return;
	_lrg_sole_marks_hide (self);
	g_array_unref (self->marks);
	g_clear_object (&self->shoe);
	g_clear_object (&self->pictures[0]);
	g_clear_object (&self->pictures[1]);
	g_free (self);
}

void
_lrg_sole_marks_set_most (LrgSoleMarks *self,
                          guint         most)
{
	self->most = most;
	while (self->marks->len > most)
		drop_first (self, 0);
}

void
_lrg_sole_marks_add (LrgSoleMarks      *self,
                     const LrgSoleMark *mark)
{
	const Mark one = { *mark, NULL, NULL, 0.0 };

	if (self->most == 0 || (mark->mud < FAINTEST && mark->water < FAINTEST))
		return;
	while (self->marks->len >= self->most)
		drop_first (self, 0);
	g_array_append_val (self->marks, one);
}

void
_lrg_sole_marks_step (LrgSoleMarks *self,
                      gdouble       seconds)
{
	guint i;

	for (i = self->marks->len; i-- > 0u;)
	{
		Mark *mark = &g_array_index (self->marks, Mark, i);

		mark->is.water *= exp (-seconds / DRIES);
		if (mark->is.water < FAINTEST && mark->is.mud < FAINTEST)
			drop_first (self, i);
	}
}

guint
_lrg_sole_marks_get_n (LrgSoleMarks *self)
{
	return self->marks->len;
}

const LrgSoleMark *
_lrg_sole_marks_get (LrgSoleMarks *self,
                     guint         index)
{
	return index < self->marks->len ? &g_array_index (self->marks, Mark, index).is : NULL;
}

/* all numbers of a mark but its side, in one order */
#define NUMBERS (15u)

static void
list_mark (LrgSoleMark *mark,
           gdouble    **out)
{
	gdouble *const list[] = { &mark->at[0], &mark->at[1], &mark->at[2], &mark->normal[0], &mark->normal[1], &mark->normal[2], &mark->turn, &mark->length, &mark->width,
		                  &mark->mud, &mark->water, &mark->color[0], &mark->color[1], &mark->color[2], &mark->time };

	G_STATIC_ASSERT (G_N_ELEMENTS (list) == NUMBERS);
	memcpy (out, list, sizeof list);
}

GBytes *
_lrg_sole_marks_pack (LrgSoleMarks *self)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	gdouble                  *numbers[NUMBERS];
	guint                     i, k;

	lrg_state_buffer_write_uint32 (buffer, self->marks->len);
	for (i = 0; i < self->marks->len; i++)
	{
		LrgSoleMark *mark = &g_array_index (self->marks, Mark, i).is;

		lrg_state_buffer_write_uint8 (buffer, (guint8) mark->side);
		list_mark (mark, numbers);
		for (k = 0; k < NUMBERS; k++)
			lrg_state_buffer_write_double (buffer, *numbers[k]);
	}
	return lrg_state_buffer_to_bytes (buffer);
}

gboolean
_lrg_sole_marks_unpack (LrgSoleMarks *self,
                        GBytes       *bytes)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);
	g_autoptr(GArray)         read = g_array_new (FALSE, TRUE, sizeof (LrgSoleMark));
	const guint32             n = lrg_state_buffer_read_uint32 (buffer);
	gdouble                  *numbers[NUMBERS];
	gboolean                  good = n <= 1000u;
	guint                     i, k;

	for (i = 0; good && i < n; i++)
	{
		LrgSoleMark mark;

		memset (&mark, 0, sizeof mark);
		mark.side = lrg_state_buffer_read_uint8 (buffer);
		list_mark (&mark, numbers);
		for (k = 0; k < NUMBERS; k++)
		{
			*numbers[k] = lrg_state_buffer_read_double (buffer);
			good = good && isfinite (*numbers[k]);
		}
		good = good && mark.side <= 1u && mark.length > 0.0 && mark.width > 0.0;
		g_array_append_val (read, mark);
	}
	if (!good || !lrg_state_buffer_check (buffer, NULL))
		return FALSE;
	for (i = 0; i < read->len; i++)
		_lrg_sole_marks_add (self, &g_array_index (read, LrgSoleMark, i));
	return TRUE;
}

/* 0 to 1, always the same for a texel */
static gfloat
speck (gint x,
       gint y)
{
	guint32 h = (guint32) x * 374761393u + (guint32) y * 668265263u;

	h = (h ^ (h >> 13)) * 1274126177u;
	return (gfloat) ((h ^ (h >> 16)) & 0xffffu) / 65535.0f;
}

/* The sole as it touches a floor, along u and with its outside at high v on the right foot:
 * lugs are full, grooves almost empty, and it is patchy. */
static void
make_pictures (LrgSoleMarks *self,
               LrgFootwear  *shoe)
{
	LrgFootwearSpec spec;
	guint           side;
	gdouble         half;

	if (self->shoe == shoe && self->pictures[0] != NULL)
		return;
	g_set_object (&self->shoe, shoe);
	lrg_footwear_get_spec (shoe, &spec);
	half = 0.6 * MAX (spec.width, spec.heel_width);
	for (side = 0; side < 2u; side++)
	{
		g_autofree guint8  *texels = g_malloc (WIDE * HIGH * 4);
		g_autoptr(GrlImage) image = NULL;
		gint                x, y, k;

		for (y = 0; y < HIGH; y++)
			for (x = 0; x < WIDE; x++)
			{
				gfloat sum = 0.0f;
				gfloat patch;

				for (k = 0; k < 4; k++)
				{
					const gdouble along = ((x + (k % 2 ? 0.75 : 0.25)) / WIDE - 0.5) * 1.05 * spec.length;
					const gdouble aside = ((y + (k / 2 ? 0.75 : 0.25)) / HIGH - 0.5) * 2.0 * half * (side == 0 ? -1.0 : 1.0);
					gdouble       height;

					if (lrg_footwear_get_profile (shoe, NULL, along, aside, &height))
						sum += height < 0.0012 ? 0.25f : 0.02f;
				}
				patch = 0.80f + 0.35f * speck (x / 7, y / 6) - 0.35f * speck (x, y);
				texels[(y * WIDE + x) * 4] = texels[(y * WIDE + x) * 4 + 1] = texels[(y * WIDE + x) * 4 + 2] = 255;
				texels[(y * WIDE + x) * 4 + 3] = (guint8) CLAMP (255.0f * sum * patch, 0.0f, 255.0f);
			}
		image = grl_image_new_from_pixels (WIDE, HIGH, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, texels);
		g_clear_object (&self->pictures[side]);
		if (image != NULL)
			self->pictures[side] = grl_texture_new_from_image (image);
	}
}

static LrgDecal *
make_decal (LrgSoleMarks      *self,
            const LrgSoleMark *mark,
            gint               order)
{
	LrgDecal    *decal = lrg_decal_new ();
	const gfloat c = cosf ((gfloat) mark->turn), s = sinf ((gfloat) mark->turn);
	const gfloat ahead[3] = { c, 0.0f, -s };
	gfloat       up[3] = { (gfloat) mark->normal[0], (gfloat) mark->normal[1], (gfloat) mark->normal[2] };
	gfloat       x[3], z[3], m[16];
	const gfloat dot = ahead[0] * up[0] + ahead[2] * up[2];
	gfloat       size;
	guint        k;

	/* along the floor the way the foot looks, and across that */
	for (k = 0; k < 3u; k++)
		x[k] = ahead[k] - up[k] * dot;
	size = MAX (sqrtf (x[0] * x[0] + x[1] * x[1] + x[2] * x[2]), 1e-6f);
	for (k = 0; k < 3u; k++)
		x[k] /= size;
	z[0] = x[1] * up[2] - x[2] * up[1];
	z[1] = x[2] * up[0] - x[0] * up[2];
	z[2] = x[0] * up[1] - x[1] * up[0];
	memset (m, 0, sizeof m);
	for (k = 0; k < 3u; k++)
	{
		m[k] = x[k] * (gfloat) (1.05 * mark->length);
		m[4u + k] = up[k] * 0.06f;
		m[8u + k] = z[k] * (gfloat) (1.2 * mark->width);
		m[12u + k] = (gfloat) mark->at[k];
	}
	m[15] = 1.0f;
	lrg_decal_set_transform (decal, m);
	lrg_decal_set_albedo_texture (decal, self->pictures[mark->side]);
	lrg_decal_set_sort_order (decal, order);
	return decal;
}

void
_lrg_sole_marks_show (LrgSoleMarks *self,
                      LrgWorld3D   *world,
                      LrgFootwear  *shoe)
{
	guint i;

	if (self->marks->len == 0 || !IsWindowReady ())
		return;
	if (self->set == NULL)
		g_set_object (&self->set, lrg_decal_component_get_world_set (world));
	if (self->set == NULL)
		return;
	make_pictures (self, shoe);
	if (self->pictures[0] == NULL || self->pictures[1] == NULL)
		return;
	for (i = 0; i < self->marks->len; i++)
	{
		Mark *mark = &g_array_index (self->marks, Mark, i);

		if (mark->mud == NULL && mark->is.mud >= FAINTEST)
		{
			mark->mud = make_decal (self, &mark->is, 1);
			lrg_decal_set_channels (mark->mud, LRG_DECAL_CHANNEL_ALBEDO | LRG_DECAL_CHANNEL_ROUGHNESS);
			lrg_decal_set_color (mark->mud, (gfloat) mark->is.color[0], (gfloat) mark->is.color[1], (gfloat) mark->is.color[2], 1.0f);
			lrg_decal_set_roughness (mark->mud, 0.95f);
			lrg_decal_set_opacity (mark->mud, (gfloat) MIN (0.15 + 0.85 * mark->is.mud, 1.0));
			lrg_decal_set_add (self->set, mark->mud);
		}
		if (mark->water == NULL && mark->is.water >= FAINTEST)
		{
			mark->water = make_decal (self, &mark->is, 0);
			/* wet is darker, and shines */
			lrg_decal_set_channels (mark->water, LRG_DECAL_CHANNEL_ALBEDO | LRG_DECAL_CHANNEL_ROUGHNESS);
			lrg_decal_set_blend (mark->water, LRG_DECAL_BLEND_MULTIPLY);
			lrg_decal_set_color (mark->water, 0.45f, 0.45f, 0.47f, 1.0f);
			lrg_decal_set_roughness (mark->water, 0.12f);
			lrg_decal_set_add (self->set, mark->water);
			mark->shown = -1.0;
		}
		/* it dries: seldom enough, for each change is sent to the chip */
		if (mark->water != NULL && fabs (mark->shown - mark->is.water) > 0.02)
		{
			mark->shown = mark->is.water;
			/* under mud one sees the mud */
			lrg_decal_set_opacity (mark->water, (gfloat) (MIN (1.1 * mark->is.water, 1.0) * (1.0 - 0.7 * mark->is.mud)));
		}
	}
}
