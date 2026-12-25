/* lrg-firmness.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How hard one thing is against another.
 */

#include "config.h"

#include <math.h>

#include "lrg-firmness-private.h"

gboolean
_lrg_firmness_is_springy (const FailureStuff *stuff)
{
	return stuff->stretch > 0.5 && stuff->tensile > 0.05 * stuff->stiffness;
}

gboolean
_lrg_firmness_is_brittle (const FailureStuff *stuff)
{
	return stuff->stretch < 0.01 && stuff->grain < 3.0 && stuff->fibres < 0.5;
}

gboolean
_lrg_firmness_is_ductile (const FailureStuff *stuff)
{
	return stuff->stretch >= 0.01 && stuff->grain < 3.0 && stuff->fibres < 0.5 && !_lrg_firmness_is_springy (stuff);
}

/* how much stronger it is when it is crushed fast, by its own curves */
static gdouble
in_haste (const LrgFailureCase *about,
          const FailureStuff   *stuff,
          gdouble               rate)
{
	gdouble slow;
	gdouble fast;

	if (!(rate > 0.0))
		return 1.0;
	if (_lrg_firmness_is_ductile (stuff))
		return _lrg_failure_get_rate_factor (about, rate);
	slow = lrg_failure_case_ask (about, "compressive-strength", 0.0, NAN);
	fast = lrg_failure_case_ask (about, "compressive-strength", rate, NAN);
	return slow > 0.0 && fast > 0.0 ? CLAMP (fast / slow, 0.1, 10.0) : 1.0;
}

gdouble
_lrg_firmness_get_pressure (const LrgFailureCase *about,
                            const FailureStuff   *stuff,
                            gdouble               width,
                            gdouble               radius,
                            gdouble               narrow,
                            gdouble               rate)
{
	const gdouble round = width / MAX (2.0 * radius, 1e-12);
	const gdouble haste = in_haste (about, stuff, rate);
	gdouble       flow;
	gdouble       hard;

	if (_lrg_firmness_is_springy (stuff))
		return G_MAXDOUBLE;
	if (_lrg_firmness_is_ductile (stuff))
	{
		/* Haste helps metal to begin to flow, not once it has hardened: hardness is
		 * three times the strength it has then (Tabor), whichever is more. */
		flow = stuff->yield * haste;
		hard = MAX (stuff->hardness, 3.0 * flow);
	}
	else
	{
		flow = stuff->compressive * haste;
		hard = MAX (stuff->hardness * haste, flow);
	}
	return flow + (hard - flow) * CLAMP ((round - 1.0) / MAX (narrow - 1.0, 1e-6), 0.0, 1.0);
}

gdouble
_lrg_firmness_get_compliance (const FailureStuff *stuff)
{
	return (1.0 - stuff->poisson * stuff->poisson) / stuff->stiffness;
}
