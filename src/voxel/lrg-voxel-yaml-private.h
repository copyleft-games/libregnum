/* lrg-voxel-yaml-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Strict YAML reading helpers shared by the voxel module's documents
 * (block registries, generator recipes, .rvoxel and .rvworld). Every
 * helper names the offending key in its LRG_VOXEL_ERROR_PARSE message.
 */

#pragma once

#include <glib-object.h>
#include <yaml-glib.h>

G_BEGIN_DECLS

/* The text of a scalar node, or NULL for a missing or non-scalar node. */
G_GNUC_INTERNAL
const gchar *
lrg_voxel_yaml_scalar (YamlNode *node);

/* The mapping of @node, or NULL with an error naming @what. */
G_GNUC_INTERNAL
YamlMapping *
lrg_voxel_yaml_mapping (YamlNode     *node,
                        const gchar  *what,
                        GError      **error);

/* The sequence of @node, or NULL with an error naming @what. */
G_GNUC_INTERNAL
YamlSequence *
lrg_voxel_yaml_sequence (YamlNode     *node,
                         const gchar  *what,
                         GError      **error);

/* Fails when @mapping has a key outside the NULL-terminated @allowed. */
G_GNUC_INTERNAL
gboolean
lrg_voxel_yaml_check_keys (YamlMapping        *mapping,
                           const gchar *const *allowed,
                           const gchar        *what,
                           GError            **error);

/* A decimal unsigned integer no larger than @max. */
G_GNUC_INTERNAL
gboolean
lrg_voxel_yaml_uint (YamlNode     *node,
                     const gchar  *what,
                     guint64       max,
                     guint64      *out,
                     GError      **error);

/* A decimal signed integer in [@min, @max]. */
G_GNUC_INTERNAL
gboolean
lrg_voxel_yaml_int (YamlNode     *node,
                    const gchar  *what,
                    gint64        min,
                    gint64        max,
                    gint64       *out,
                    GError      **error);

/* A finite number in [@min, @max]. */
G_GNUC_INTERNAL
gboolean
lrg_voxel_yaml_double (YamlNode     *node,
                       const gchar  *what,
                       gdouble       min,
                       gdouble       max,
                       gdouble      *out,
                       GError      **error);

/* true/false/yes/no/on/off. */
G_GNUC_INTERNAL
gboolean
lrg_voxel_yaml_bool (YamlNode     *node,
                     const gchar  *what,
                     gboolean     *out,
                     GError      **error);

/* "#rgb", "#rrggbb", "#rrggbbaa" or a sequence [r, g, b] / [r, g, b, a]. */
G_GNUC_INTERNAL
gboolean
lrg_voxel_yaml_color (YamlNode     *node,
                      const gchar  *what,
                      guint8       *out_rgba,
                      GError      **error);

/* An enum value by its nick (e.g. "opaque"). */
G_GNUC_INTERNAL
gboolean
lrg_voxel_yaml_enum (YamlNode     *node,
                     GType         enum_type,
                     const gchar  *what,
                     gint         *out,
                     GError      **error);

/* A sequence of exactly @n numbers. */
G_GNUC_INTERNAL
gboolean
lrg_voxel_yaml_vector (YamlNode     *node,
                       const gchar  *what,
                       guint         n,
                       gdouble      *out,
                       GError      **error);

/* Parses @data into @parser and returns its root mapping. */
G_GNUC_INTERNAL
YamlMapping *
lrg_voxel_yaml_load_root (YamlParser   *parser,
                          const gchar  *data,
                          gssize        length,
                          const gchar  *what,
                          GError      **error);

G_END_DECLS
