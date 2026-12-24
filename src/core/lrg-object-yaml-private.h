/* lrg-object-yaml-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Small settings objects as YAML: a mapping from property names to values,
 * read strictly.  Numbers, switches, strings, enums (nicks) and flags (nicks
 * joined with "+") are understood; other properties are left alone.
 */

#pragma once

#include <glib-object.h>
#include <yaml-glib.h>

G_BEGIN_DECLS

/* Looks at a value before it is set: FALSE, with a reason in @out_reason
 * (static), refuses it. */
typedef gboolean (*LrgObjectYamlCheck) (GObject      *object,
                                        const gchar  *property,
                                        const GValue *value,
                                        const gchar **out_reason);

/* Sets the properties of @object from YAML text.  Unknown names, wrong
 * types and values out of range fail with "source: /name: reason". */
G_GNUC_INTERNAL gboolean _lrg_object_yaml_read (GObject             *object,
                                                const gchar         *data,
                                                gssize               length,
                                                const gchar         *source,
                                                LrgObjectYamlCheck   check,
                                                GQuark               domain,
                                                gint                 code,
                                                GError             **error);

/* The properties that differ from their defaults, and @always (nullable). */
G_GNUC_INTERNAL YamlNode * _lrg_object_yaml_write (GObject     *object,
                                                   const gchar *always);

G_END_DECLS
