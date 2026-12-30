/* lrg-hydraulics-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the pump of a level's hydraulics does, for who plays its sound.
 */

#pragma once

#include "lrg-hydraulics-component.h"

G_BEGIN_DECLS

typedef struct
{
	gboolean running;           /* whether it is turned */
	gboolean asked;             /* whether a lever is out of its middle */
	gdouble  most;              /* W that it takes at most */
	gdouble  watts;             /* that it is given now */
	gdouble  needs;             /* Pa, the most that a cylinder with its lever out has; 0: none */
	gdouble  relief;            /* W that are lost in the relief valve */
} HydraulicsPumpState;

/* It only looks.  FALSE while there is no circuit; @out is zero then, but for @running and @most. */
G_GNUC_INTERNAL gboolean _lrg_hydraulics_component_read_pump (LrgHydraulicsComponent *self,
                                                              HydraulicsPumpState    *out);

G_END_DECLS
