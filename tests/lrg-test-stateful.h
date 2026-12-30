/* lrg-test-stateful.h - saving, loading and damaged states of one LrgSimStateful
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <string.h>
#include <libregnum.h>

static inline GBytes *
test_state_of (gpointer is)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (is), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static inline gboolean
test_put_state (gpointer   is,
                GBytes    *state,
                GError   **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (state);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (is), buffer, error);
}

/* @is goes on from its state to the bit; @go does the same each time. */
static inline void
test_state_goes_on (gpointer   is,
                    void     (*go) (gpointer is))
{
	g_autoptr(GBytes) before = test_state_of (is);
	g_autoptr(GBytes) first = NULL;
	g_autoptr(GBytes) again = NULL;
	g_autoptr(GError) error = NULL;

	go (is);
	first = test_state_of (is);
	g_assert_false (g_bytes_equal (before, first));
	g_assert_true (test_put_state (is, before, &error));
	g_assert_no_error (error);
	{
		g_autoptr(GBytes) same = test_state_of (is);

		g_assert_true (g_bytes_equal (before, same));
	}
	go (is);
	again = test_state_of (is);
	g_assert_true (g_bytes_equal (first, again));
}

/* Bytes that are wrong are refused with an error and change nothing, or are numbers that can
 * be, and then it goes on with them. */
static inline void
test_state_damaged (gpointer   is,
                    void     (*go) (gpointer is),
                    guint32    seed)
{
	g_autoptr(GBytes) state = test_state_of (is);
	g_autoptr(GRand)  dice = g_rand_new_with_seed (seed);
	const guint8     *data;
	gsize             size;
	guint             i, k, refused = 0;

	data = g_bytes_get_data (state, &size);
	for (i = 0; i < 1500; i++)
	{
		g_autofree guint8 *bad = g_memdup2 (data, size);
		const gsize        ends = i % 4 == 0 ? (gsize) g_rand_int_range (dice, 0, (gint32) size) : size;
		g_autoptr(GBytes)  piece = NULL;
		g_autoptr(GBytes)  now = NULL;
		g_autoptr(GError)  error = NULL;

		for (k = 0; k < 1 + i % 3; k++)
			bad[g_rand_int_range (dice, 0, (gint32) size)] = (guint8) g_rand_int_range (dice, 0, 256);
		piece = g_bytes_new (bad, ends);
		if (test_put_state (is, piece, &error))
		{
			g_assert_no_error (error);
			go (is);
			g_assert_true (test_put_state (is, state, NULL));
			continue;
		}
		g_assert_nonnull (error);
		refused++;
		now = test_state_of (is);
		g_assert_true (g_bytes_equal (state, now));
	}
	g_assert_cmpuint (refused, >, 300);
}
