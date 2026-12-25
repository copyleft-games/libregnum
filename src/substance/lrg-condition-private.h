/* lrg-condition-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the files of LrgCondition share.
 */

#pragma once

#include <glib-object.h>
#include "lrg-condition.h"

G_BEGIN_DECLS

/* Spots an unseen thing is worked out with, whatever it is kept in. */
#define LRG_CONDITION_COARSE (64)
/* Most small steps in one lrg_condition_advance(). */
#define LRG_CONDITION_STEPS  (64)

typedef struct
{
	LrgConditionChannel def;
	LrgConditionLawFunc func;
	gpointer            user_data;
	GDestroyNotify      destroy;
} LrgConditionChannelInfo;

const LrgConditionChannelInfo *_lrg_condition_kinds_info       (LrgConditionKinds *self,
                                                                guint              channel);
guint                          _lrg_condition_kinds_n_channels (LrgConditionKinds *self);
guint                          _lrg_condition_kinds_n_layers   (LrgConditionKinds *self);
/* Without the built-in ones. */
LrgConditionKinds             *_lrg_condition_kinds_new_empty  (void);

/* The spots of a surface at one detail. */
typedef struct
{
	guint    n;
	gfloat  *area;       /* m2 */
	gfloat  *position;   /* 3 n */
	guint    n_links;
	guint32 *link;       /* 2 n_links: the higher one, the lower one */
	gfloat  *reach;      /* width of the border by the distance */
	gfloat  *fall;       /* share of what runs off the higher one that goes this way */
	gfloat  *step;       /* m between them */
	guint8  *lowest;     /* no neighbour is lower */
	guint    n_down;
	guint32 *down;       /* links that fall, those from the highest spots first */
} LrgConditionLevel;

/* @detail: the number of spots, or a power of two below it. */
const LrgConditionLevel *_lrg_condition_surface_level  (LrgConditionSurface *self,
                                                        guint                detail);
/* The picture its spots lie in; NULL when they lie in none. */
const guint32           *_lrg_condition_surface_texels (LrgConditionSurface *self,
                                                        guint               *width,
                                                        guint               *height);
/* The nearest detail there is, not finer than @detail. */
guint                    _lrg_condition_surface_detail (LrgConditionSurface *self,
                                                        guint                detail);

/* Which of @coarse spots the spot @i of @fine is in. */
static inline guint
_lrg_condition_parent (guint i,
                       guint fine,
                       guint coarse)
{
	/* nearly always both are powers of two */
	if (((fine & (fine - 1)) | (coarse & (coarse - 1))) == 0)
		return i >> (__builtin_ctz (fine) - __builtin_ctz (coarse));
	return (guint) ((((guint64) i + 1) * coarse - 1) / fine);
}

/* The next step down from a detail: a quarter, and at last one record. */
static inline guint
_lrg_condition_coarser (guint detail)
{
	guint d = 1;

	if (detail <= 16)
		return 1;
	while (d * 4 < detail)
		d *= 4;
	return d;
}

/* The pieces between two times, the first and the last one cut. */
void     _lrg_condition_history_cut   (LrgConditionHistory  *self,
                                       gdouble               from,
                                       gdouble               to,
                                       GArray               *spells);
void     _lrg_condition_spell_add     (LrgConditionSpell       *sum,
                                       const LrgConditionSpell *more);
void     _lrg_condition_history_write (LrgConditionHistory  *self,
                                       GByteArray           *out);
gboolean _lrg_condition_history_read  (LrgConditionHistory  *self,
                                       const guint8        **data,
                                       const guint8         *end);
gsize    _lrg_condition_history_memory (LrgConditionHistory *self);

/* Numbers in as few bytes as they need. */
void     _lrg_condition_put_uint (GByteArray    *out,
                                  guint64        value);
gboolean _lrg_condition_get_uint (const guint8 **data,
                                  const guint8  *end,
                                  guint64       *value);
void     _lrg_condition_put_float (GByteArray    *out,
                                   gdouble        value);
gboolean _lrg_condition_get_float (const guint8 **data,
                                   const guint8  *end,
                                   gdouble       *value);

static inline guint64
_lrg_condition_zigzag (gint64 v)
{
	return ((guint64) v << 1) ^ (guint64) (v >> 63);
}

static inline gint64
_lrg_condition_unzigzag (guint64 v)
{
	return (gint64) (v >> 1) ^ -(gint64) (v & 1);
}

/* Whether anything of it is kept by spot. */
gboolean _lrg_condition_has_spots (const LrgCondition *self);

/* Whether two conditions are the same but for @steps of the precision. */
gboolean _lrg_condition_is_like (const LrgCondition *a,
                                 const LrgCondition *b,
                                 gdouble             steps);
/* Whether they are the same but for that share of what is most in either. */
gboolean _lrg_condition_is_close (const LrgCondition *a,
                                  const LrgCondition *b,
                                  gdouble             share);
/* What was written with other kinds, written with these. */
GBytes  *_lrg_condition_translate (GBytes            *bytes,
                                   LrgConditionKinds *from,
                                   LrgConditionKinds *to,
                                   const guint       *channels,
                                   const guint       *layers);

/* All spots of a channel, to be changed; they are there afterwards.  NULL for a thing
 * without spots.  Say when it is done, and never keep them. */
gfloat *_lrg_condition_edit   (LrgCondition *self,
                               guint         channel);
void    _lrg_condition_edited (LrgCondition *self,
                               guint         channel);

G_END_DECLS
