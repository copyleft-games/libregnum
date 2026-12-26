/* lag-compensation-demo.c - Shots judged by what the shooter saw, headless
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A bot runs to and fro at 6 m/s in front of a player who never misses: it
 * always aims at the middle of the head or chest on its own screen. The
 * server judges every shot twice, against the present and against the past
 * the shooter saw, for a range of round trips.
 *
 * With compensation all shots count until the lag passes the rewind limit;
 * without it hardly any do, even on a good line. Exits with 1 if not.
 */

#include <libregnum.h>
#include <math.h>
#include <stdlib.h>

#define BOT            (1)
#define SHOOTER        (2)
#define TICK           (1.0 / 60.0)
#define INTERPOLATION  (0.05)     /* clients draw others this far behind */
#define MAX_REWIND     (0.25)

enum
{
    TAG_CHEST,
    TAG_HEAD
};

/* Where the bot is: 8 m to and fro, 20 m away */
static LrgLagPose
bot_at (gdouble time)
{
    LrgLagPose pose = { { 20.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } };
    gdouble along = fmod (time * 6.0, 16.0);

    pose.position[2] = (gfloat) (along < 8.0 ? along : 16.0 - along);
    return pose;
}

/* One minute of shots with this round trip */
static void
duel (gdouble  round_trip,
      guint   *n_shots,
      guint   *n_at_heads,
      guint   *n_present,
      guint   *n_past,
      guint   *n_heads)
{
    g_autoptr(LrgLagCompensator) lag = lrg_lag_compensator_new (MAX_REWIND);
    LrgLagShape body[2] = {
        { LRG_LAG_SHAPE_CAPSULE, 0, TAG_CHEST, { 0, 0.3f, 0 }, { 0, 1.3f, 0 }, 0.3f },
        { LRG_LAG_SHAPE_SPHERE, 0, TAG_HEAD, { 0, 1.75f, 0 }, { 0, 0, 0 }, 0.13f }
    };
    guint tick;

    *n_shots = *n_at_heads = *n_present = *n_past = *n_heads = 0;
    lrg_lag_compensator_add_entity (lag, BOT, body, G_N_ELEMENTS (body), 1, NULL);

    for (tick = 0; tick < 3600; tick++)
    {
        gdouble now = tick * TICK;
        LrgLagPose pose = bot_at (now);
        gboolean at_head = tick % 40 == 0;
        LrgLagQuery shot = { 0 };
        LrgLagPose seen;
        LrgLagHit hit;
        gdouble drawn;

        /* 1. The server's step ends with a record of everybody */
        lrg_lag_compensator_record (lag, BOT, now, &pose, 1, FALSE);
        if (tick < 60 || tick % 20 != 0)
            continue;

        /* 2. A shot arrives. It was aimed at the bot as it was drawn then */
        drawn = now - round_trip - INTERPOLATION;
        seen = bot_at (drawn);
        shot.now = now;
        shot.origin[1] = 1.6f;
        shot.origin[2] = 4.0f;
        shot.direction[0] = seen.position[0];
        shot.direction[1] = (at_head ? 1.75f : 1.0f) - shot.origin[1];
        shot.direction[2] = seen.position[2] - shot.origin[2];
        shot.max_distance = 100.0f;
        shot.ignore = SHOOTER;
        shot.has_ignore = TRUE;
        (*n_shots)++;
        *n_at_heads += at_head;

        /* 3. Judged now, and as the shooter saw it */
        shot.view_time = now;
        if (lrg_lag_compensator_cast (lag, &shot, NULL))
            (*n_present)++;
        shot.view_time = lrg_lag_compensator_resolve_view_time (lag, now, round_trip,
                                                                INTERPOLATION, drawn, 0.03);
        if (lrg_lag_compensator_cast (lag, &shot, &hit))
        {
            (*n_past)++;
            if (hit.tag == TAG_HEAD)
                (*n_heads)++;
        }
    }
}

int
main (int   argc,
      char *argv[])
{
    static const gdouble round_trips[] = { 0.0, 0.05, 0.1, 0.2, 0.4 };
    gboolean ok = TRUE;
    guint i;

    g_print ("round trip   shots   hits now   hits compensated   heads\n");
    for (i = 0; i < G_N_ELEMENTS (round_trips); i++)
    {
        guint shots;
        guint at_heads;
        guint present;
        guint past;
        guint heads;

        duel (round_trips[i], &shots, &at_heads, &present, &past, &heads);
        g_print ("%7.0f ms %7u %10u %18u %7u\n", round_trips[i] * 1000.0, shots, present, past, heads);

        /* Within the limit every shot counts, beyond it most do not */
        if (round_trips[i] + INTERPOLATION <= MAX_REWIND + 1e-9)
            ok = ok && past == shots && heads == at_heads;
        else
            ok = ok && past < shots / 2;
        /* At 0 ms the interpolation delay alone puts the bot's edge there */
        if (round_trips[i] > 0.0)
            ok = ok && present < shots / 10;
    }
    g_print ("%s\n", ok ? "all as it should be" : "FAILED");
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
