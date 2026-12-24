/* lrg-air-names-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Names for the things of the air in a level that are the same each time the
 * level is loaded and on every machine.  A GUID is not: a level that was written
 * by hand has none, and then every load makes new ones.
 */

#pragma once

#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

typedef struct
{
	GHashTable *by_name;         /* gchar * -> LrgEntity3D *, no references */
	GHashTable *by_entity;       /* the other way round */
} AirNames;

/* Path, "#" and which one of that path it is. */
G_GNUC_INTERNAL AirNames *    _lrg_air_names_new  (LrgWorld3D  *world);
G_GNUC_INTERNAL void          _lrg_air_names_free (AirNames    *self);
G_GNUC_INTERNAL const gchar * _lrg_air_names_get  (AirNames    *self,
                                                   LrgEntity3D *entity);
/* By GUID, and when nothing has it by name. */
G_GNUC_INTERNAL LrgEntity3D * _lrg_air_names_find (AirNames    *self,
                                                   LrgWorld3D  *world,
                                                   const gchar *guid,
                                                   const gchar *name);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (AirNames, _lrg_air_names_free)

G_END_DECLS
