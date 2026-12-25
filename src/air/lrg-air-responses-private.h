/* lrg-air-responses-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What LrgAirSound uses of LrgAirResponses: runs of the waves that are done a
 * little at a time, and responses made of what is known.
 */

#pragma once

#include "lrg-air-responses.h"
#include "lrg-air-wave-private.h"

G_BEGIN_DECLS

#define AIR_MAX_ECHOES 6

/* A run of the waves from one place, in parts that can be done by different
 * threads: only those that begin and go on need the one of the graphics card. */
typedef struct _AirRun AirRun;

/* Finds out who listens. */
G_GNUC_INTERNAL AirRun   * _lrg_air_run_prepare (LrgAirResponses  *store,
                                                 LrgAirSnapshot   *snapshot,
                                                 guint             level,
                                                 guint             place,
                                                 gfloat            seconds,
                                                 gfloat            reach,
                                                 GError          **error);
/* Works out the fields, on any thread and @threads of the processor, 0 for
 * all. */
G_GNUC_INTERNAL gboolean   _lrg_air_run_begin (AirRun           *run,
                                               guint             threads,
                                               GError          **error);
/* Then gives them something to run on, in two calls: until @out_done. */
G_GNUC_INTERNAL gboolean   _lrg_air_run_start (AirRun           *run,
                                               LrgAirBackend     backend,
                                               LrgGpuCompute    *compute,
                                               AirWavePrograms  *programs,
                                               gboolean         *out_done,
                                               GError          **error);
/* It is made while playing and can be forgotten. */
G_GNUC_INTERNAL void       _lrg_air_run_set_live (AirRun        *run);
/* Goes on for some steps.  Returns TRUE when all is recorded.  Without @wait
 * the end can take some calls longer. */
G_GNUC_INTERNAL gboolean   _lrg_air_run_step  (AirRun           *run,
                                               guint             steps,
                                               gboolean          wait);
/* The place it is from, and the level of the grid it uses. */
G_GNUC_INTERNAL guint        _lrg_air_run_get_place      (AirRun *run,
                                                          guint  *out_level);
G_GNUC_INTERNAL gboolean   _lrg_air_run_is_recorded (AirRun     *run);
/* Puts the responses into the store.  FALSE when the graphics card lost some of
 * them. */
G_GNUC_INTERNAL gboolean   _lrg_air_run_finish (AirRun          *run);
G_GNUC_INTERNAL void       _lrg_air_run_free  (AirRun           *run);

/* Whether what is worked out ahead around a point has room beside what is there,
 * or would only drive out what is as near. */
G_GNUC_INTERNAL gboolean   _lrg_air_responses_has_room (LrgAirResponses *self,
                                                        const gfloat    *point,
                                                        gfloat           radius);

/* The nearest place within @radius that @point sees, or -1. */
G_GNUC_INTERNAL gint       _lrg_air_responses_find_place (LrgAirResponses *self,
                                                          LrgAirSnapshot  *snapshot,
                                                          const gfloat    *point,
                                                          gfloat           radius);

/* A response made for two points, cut into what comes first from one
 * direction and the rest for each ear.  Direct sound and echoes in sight are
 * not in it: they are played apart. */
typedef struct
{
	guint      n_early;          /* samples */
	guint      n_late;
	gfloat    *early;
	gfloat    *left;
	gfloat    *right;
	gfloat     lead;             /* seconds it begins before the first arrival */
	gfloat     top;              /* Hz: waves below, 0 for none */
	gfloat     quality;          /* 0 paths alone .. 1 fresh waves */
	gfloat     arrival_gain;     /* of the first arrival, 0 when the waves have it */
	gfloat     hidden_gain;      /* the same for a source out of sight close by */
	gboolean   has_path;
	LrgAirPath path;
	guint      n_echoes;
	LrgAirEcho echoes[AIR_MAX_ECHOES];
	guint      n_walls;          /* on the straight line, when it is not in sight */
	gfloat     wall_loss[LRG_AIR_N_BANDS];
	gfloat     distance;
	guint64    stamp;            /* of the store when it was made */
} AirImpulse;

G_GNUC_INTERNAL AirImpulse * _lrg_air_impulse_new  (LrgAirResponses *store,
                                                    LrgAirPaths     *paths,
                                                    const gfloat    *source,
                                                    const gfloat    *listener,
                                                    guint            rate,
                                                    gfloat           seconds);
G_GNUC_INTERNAL void         _lrg_air_impulse_free (AirImpulse      *impulse);

/* Goes up with every change of the store. */
G_GNUC_INTERNAL guint64      _lrg_air_responses_get_stamp (LrgAirResponses *self);

/* Whether the file at @path was written by lrg_air_responses_save(), of any
 * version and whole or not, or is empty: it may be replaced. */
G_GNUC_INTERNAL gboolean     _lrg_air_responses_is_ours (const gchar *path);

G_END_DECLS
