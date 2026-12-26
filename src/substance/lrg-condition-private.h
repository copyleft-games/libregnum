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
#include "lrg-condition-store.h"
#include "lrg-condition-settings.h"

G_BEGIN_DECLS

/* Spots an unseen thing is worked out with, whatever it is kept in. */
#define LRG_CONDITION_COARSE (64)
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

/* The numbers of LrgConditionSettings; the table in its file says what each is. */
typedef struct
{
	gdouble drying_speed;
	gdouble soaking_speed;
	gdouble wicking_speed;
	gdouble running_speed;
	gdouble fastest_run;
	gdouble drip_time;
	gdouble washing_speed;
	gdouble warming_speed;
	gdouble rust_speed;
	gdouble rust_creep;
	gdouble rust_streaks;
	gdouble streak_length;
	gdouble pixel;
	gdouble spots_by_pixel;
	gdouble finest;
	gdouble finest_kept;
	gdouble most_steps;
	gdouble settle_time;
	gdouble quiet_time;
	gdouble near_step;
	gdouble quiet_step;
	gdouble far_step;
	gdouble fade_time;
	gdouble budget_bytes;
	gdouble budget_spots;
	gdouble budget_waking;
	gdouble awake_share;
} LrgConditionNumbers;

/* @settings: %NULL for things of a game that made them itself: all of it, as in life. */
const LrgConditionNumbers *_lrg_condition_numbers          (LrgConditionSettings *settings);
gboolean                   _lrg_condition_settings_channel (LrgConditionSettings *settings,
                                                            LrgConditionKinds    *kinds,
                                                            guint                 channel);
gboolean                   _lrg_condition_settings_layer   (LrgConditionSettings *settings,
                                                            LrgConditionKinds    *kinds,
                                                            guint                 layer);
/* What the parts of LrgSubstanceParts that have to do with conditions are, as bits. */
#define LRG_CONDITION_PART_SOAKING  (1u << 0)
#define LRG_CONDITION_PART_DECAY    (1u << 1)
#define LRG_CONDITION_PART_HEAT     (1u << 2)
#define LRG_CONDITION_PART_BREAKING (1u << 3)
#define LRG_CONDITION_PART_ALL      (15u)

/* the block "condition:" of a whole project.ryaml */
G_GNUC_INTERNAL
LrgConditionSettings      *_lrg_condition_settings_new_from_project (const gchar  *text,
                                                                     GError      **error);
/* @self (or the usual ones) as the parts have it for @thing: only the kinds that are on,
 * with their factors; NULL when none is. */
LrgConditionSettings      *_lrg_condition_settings_for     (LrgConditionSettings *self,
                                                            GObject              *thing);
gboolean                   _lrg_condition_settings_equal   (LrgConditionSettings *a,
                                                            LrgConditionSettings *b);
/* Another one for each change of any kinds. */
guint64                    _lrg_condition_kinds_stamp      (LrgConditionKinds    *kinds);

typedef struct _LrgConditionLevel LrgConditionLevel;
typedef struct _LrgConditionSlope LrgConditionSlope;

/* Which way water goes over the spots of a detail, for a pose. */
struct _LrgConditionSlope
{
	guint    n;
	gboolean still;      /* nothing falls */
	gfloat  *height;     /* m */
	gfloat  *flat;       /* how much of a puddle stands on it, 0 .. 1 */
	gfloat  *pond;       /* m of water until it runs over */
	guint8  *hem;        /* what comes here drips */
	gfloat  *fall;       /* by link: share of what runs off the higher one that goes this
	                      * way; below 0 from the second to the first */
	gfloat  *steep;      /* by link: metres down by metre, from the first to the second */
	guint32 *order;      /* each spot before those it runs to */
	guint32 *first;      /* n + 1: where those begin in @to */
	guint32 *to;
	gfloat  *share;
	guint32 *pool;       /* number of the level piece or pond it is part of, or G_MAXUINT32 */
	guint    n_pools;
	guint32 *pool_first; /* n_pools + 1: where those of each begin in @pool_cell */
	guint32 *pool_cell;
	gdouble  mean_flat;
	gdouble  mean_pond;
};

/* The spots of a surface at one detail. */
struct _LrgConditionLevel
{
	guint    n;
	gfloat   spacing;    /* m, the root of the mean area */
	gfloat  *area;       /* m2 */
	gfloat  *position;   /* 3 n */
	gfloat  *normal;     /* 3 n */
	gfloat  *way;        /* -0.5 .. 0.5: where water finds its way more easily */
	guint8  *part;       /* that it moves with */
	guint8  *rim;        /* the surface ends here */
	guint    n_links;
	guint32 *link;       /* 2 n_links */
	gfloat  *reach;      /* width of the border by the distance */
	gfloat  *step;       /* m between them */
	const LrgConditionLevel *finest;   /* of the same shape */
	LrgConditionSlope *rest;   /* as it was made, with -y down */
};

/* @detail: the number of spots, or a power of two below it. */
const LrgConditionLevel *_lrg_condition_surface_level  (LrgConditionSurface *self,
                                                        guint                detail);
gfloat _lrg_condition_noise (const gfloat *p,
                             gfloat        scale,
                             guint32       seed);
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

/* The time it has: goes back only when another world is loaded. */
G_GNUC_INTERNAL
gdouble  _lrg_condition_store_get_time (LrgConditionStore    *self);
/* As lrg_condition_store_load() of a world in which nothing has happened yet, at @time. */
G_GNUC_INTERNAL
void     _lrg_condition_store_forget   (LrgConditionStore    *self,
                                        gdouble               time);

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

/* The rows of heights of a pose, 4 floats by part. */
gfloat  *_lrg_condition_rows_new (const gfloat *matrices,
                                  guint         n_parts,
                                  const gfloat *gravity);
void     _lrg_condition_set_rows (LrgCondition *self,
                                  const gfloat *rows,
                                  guint         n_parts);

/* How many spots were worked out since it was asked last, times the steps. */
guint    _lrg_condition_take_work (LrgCondition *self);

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

/* ---- lrg-condition-flow.c ---- */

/* What the laws of water need, worked out once. */
typedef struct
{
	gdouble capacity;    /* kg/m2 in it */
	gdouble uptake2;     /* kg2/(m4 s) */
	gdouble film;        /* kg/m2 that stay on what is steep */
	gdouble puddle;      /* and on what is level */
	gdouble critical;    /* kg/m2 in and on it, below which it dries slower */
	gdouble spread;      /* m2/s */
	gdouble climb;       /* m */
	gdouble run;         /* strength of running */
	gdouble fastest;     /* m/s */
	gdouble drip_time;   /* s */
} LrgConditionSoil;

/* What a spell does to something that soaks, by second. */
typedef struct
{
	gdouble duration;
	gdouble rain;       /* kg/(m2 s) that go on it */
	gdouble drying;     /* kg/(m2 s) from a full spot */
	gdouble rain_time;
	gdouble showers;
	gdouble damp_time;
} LrgConditionSoaking;

/* @rows: 4 floats for each part, with which a point of it has its height, and as long
 * as gravity is strong; NULL for the rest pose. */
LrgConditionSlope *_lrg_condition_slope_new  (const LrgConditionLevel *level,
                                              const gfloat            *rows,
                                              guint                    n_parts);
void               _lrg_condition_slope_free (LrgConditionSlope       *slope);

void    _lrg_condition_soil_init       (LrgConditionSoil          *soil,
                                        const LrgConditionTraits  *traits,
                                        const LrgConditionNumbers *numbers);
gdouble _lrg_condition_hold            (const LrgConditionSoil    *soil,
                                        gdouble                    flat,
                                        gdouble                    pond);
gdouble _lrg_condition_sip             (const LrgConditionSoil    *soil,
                                        gdouble                    in,
                                        gdouble                    seconds);
void    _lrg_condition_soak_spot       (gdouble                   *in,
                                        gdouble                   *on,
                                        const LrgConditionSoaking *s,
                                        const LrgConditionSoil    *soil,
                                        gdouble                    hold,
                                        gdouble                   *dripped,
                                        gdouble                   *dried);
gdouble _lrg_condition_damp_for        (gdouble                    in,
                                        gdouble                    on,
                                        const LrgConditionSoaking *s,
                                        const LrgConditionSoil    *soil,
                                        gdouble                    hold);
gdouble _lrg_condition_soak_longest    (const LrgConditionSoil    *soil,
                                        gdouble                    spot,
                                        guint                      most);
gboolean _lrg_condition_soak_runs      (const LrgConditionLevel   *level,
                                        const LrgConditionSlope   *slope,
                                        const LrgConditionSoil    *soil,
                                        const gfloat              *in,
                                        const gfloat              *on);
guint   _lrg_condition_soak_steps_for  (const LrgConditionLevel   *level,
                                        const LrgConditionSlope   *slope,
                                        const LrgConditionSoil    *soil,
                                        const gfloat              *in,
                                        const gfloat              *on,
                                        gdouble                    area,
                                        gdouble                    seconds,
                                        guint                      most);
void    _lrg_condition_soak_steps      (const LrgConditionLevel   *level,
                                        const LrgConditionSlope   *slope,
                                        const LrgConditionSoil    *soil,
                                        const LrgConditionSoaking *s,
                                        gfloat                    *in,
                                        gfloat                    *on,
                                        guint                      steps,
                                        gdouble                   *dripped,
                                        gdouble                   *dried);

/* what @self was made with */
LrgConditionKinds         *_lrg_condition_get_kinds        (const LrgCondition   *self);

/* kg of liquid that fell off a thing since this was asked last; from the first question on
 * it is counted, while somebody is near. */
G_GNUC_INTERNAL gdouble _lrg_condition_store_take_dripped (LrgConditionStore *self,
                                                           guint32            id);
/* kg/(m2 s) that a wet upright face of @width metres loses in @weather. */
G_GNUC_INTERNAL gdouble _lrg_condition_drying_of (const LrgConditionWeather *weather,
                                                  gdouble                    width);

G_END_DECLS
