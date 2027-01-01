/* lrg-smoke-threads.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-smoke-threads-private.h"

#define LASTS 2.3f         /* s, a guess: films show such holes for one to three */

GArray *
_lrg_smoke_threads_new (void)
{
	return g_array_new (FALSE, FALSE, sizeof (SmokeThread));
}

void
_lrg_smoke_threads_add (GArray       *self,
                        const gfloat *low,
                        const gfloat *high,
                        const gfloat *from,
                        const gfloat *to,
                        gfloat        radius)
{
	SmokeThread one;
	gfloat      first = 0.0f, last = 1.0f;
	guint       k;

	if (!(radius > 0.0f) || !isfinite (radius))
		return;
	for (k = 0; k < 3; k++)
	{
		const gfloat way = to[k] - from[k];
		gfloat       a, b;

		if (!isfinite (from[k]) || !isfinite (to[k]))
			return;
		if (fabsf (way) < 1e-6f)
		{
			if (from[k] < low[k] || from[k] > high[k])
				return;
			continue;
		}
		a = (low[k] - from[k]) / way;
		b = (high[k] - from[k]) / way;
		first = MAX (first, MIN (a, b));
		last = MIN (last, MAX (a, b));
	}
	if (!(last > first))
		return;
	memset (&one, 0, sizeof one);
	for (k = 0; k < 3; k++)
	{
		one.from[k] = from[k] + first * (to[k] - from[k]);
		one.to[k] = from[k] + last * (to[k] - from[k]);
	}
	one.radius = MIN (radius, 0.1f);
	/* the parts of one way, a step each, have the same one */
	one.seed = fmodf (17.0f * (to[0] - from[0]) + 31.0f * (to[1] - from[1]) + 13.0f * from[1], 60.0f);
	if (self->len >= SMOKE_THREADS)
		g_array_remove_index (self, 0);
	g_array_append_val (self, one);
}

void
_lrg_smoke_threads_step (GArray       *self,
                         const gfloat *wind,
                         gfloat        dt)
{
	guint i, k;

	for (i = self->len; i > 0; i--)
	{
		SmokeThread *one = &g_array_index (self, SmokeThread, i - 1u);

		one->age += dt;
		for (k = 0; wind != NULL && k < 3; k++)
		{
			one->from[k] += wind[k] * dt;
			one->to[k] += wind[k] * dt;
		}
		if (one->age > LASTS)
			g_array_remove_index (self, i - 1u);
	}
}

/* Some calibres wide at once, for the air behind a bullet is torn; then as wide as a wake gets, by
 * the root of its age, and as clear as it still is (guesses after films). */
void
_lrg_smoke_threads_upload (GArray       *self,
                           Shader        shader,
                           const gfloat *shift)
{
	gfloat     a[SMOKE_THREADS][4], b[SMOKE_THREADS][4], c[SMOKE_THREADS][4];
	const gint n = (gint) MIN (self->len, SMOKE_THREADS);
	gint       i, k;

	SetShaderValue (shader, GetShaderLocation (shader, "wakes"), &n, SHADER_UNIFORM_INT);
	if (n == 0)
		return;
	for (i = 0; i < n; i++)
	{
		const SmokeThread *one = &g_array_index (self, SmokeThread, i);
		const gfloat       left = 1.0f - one->age / LASTS;

		for (k = 0; k < 3; k++)
		{
			a[i][k] = one->from[k] + (shift != NULL ? shift[k] : 0.0f);
			b[i][k] = one->to[k] + (shift != NULL ? shift[k] : 0.0f);
		}
		a[i][3] = 9.0f * one->radius + 0.17f * sqrtf (one->age);
		b[i][3] = 0.97f * MIN (1.6f * left, 1.0f);
		c[i][0] = 0.004f + 0.07f * one->age;
		c[i][1] = 1.7f * one->seed + 1.5f * one->age;
		c[i][2] = c[i][3] = 0.0f;
	}
	SetShaderValueV (shader, GetShaderLocation (shader, "wakeA"), a, SHADER_UNIFORM_VEC4, n);
	SetShaderValueV (shader, GetShaderLocation (shader, "wakeB"), b, SHADER_UNIFORM_VEC4, n);
	SetShaderValueV (shader, GetShaderLocation (shader, "wakeC"), c, SHADER_UNIFORM_VEC4, n);
}
