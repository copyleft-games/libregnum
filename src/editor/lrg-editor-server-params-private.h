/* lrg-editor-server-params-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Reading the parameters of the studio IPC methods (mesh.*, render.*,
 * pixel.*, ...).  A parameter that is absent leaves the default in place; one
 * of the wrong type or out of range is an error that names it.
 */

#pragma once

#include <errno.h>
#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <graylib.h>

#include "lrg-editor-server.h"
#include "lrg-editor-job.h"

G_BEGIN_DECLS

static inline gboolean
sp_has (JsonObject  *p,
        const gchar *key)
{
	return p != NULL && json_object_has_member (p, key) && !JSON_NODE_HOLDS_NULL (json_object_get_member (p, key));
}

static inline gboolean
sp_bad (GError      **error,
        const gchar  *key,
        const gchar  *want)
{
	g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS, "'%s' must be %s", key, want);
	return FALSE;
}

/* Errors of the engine go out as "failed". */
static inline gpointer
sp_fail (GError **error,
         GError  *local)
{
	g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "%s",
	             local != NULL ? local->message : "failed");
	return NULL;
}

static inline gboolean
sp_str (JsonObject   *p,
        const gchar  *key,
        gboolean      required,
        const gchar **out,
        GError      **error)
{
	JsonNode *n;

	*out = NULL;
	if (!sp_has (p, key))
		return required ? sp_bad (error, key, "given") : TRUE;
	n = json_object_get_member (p, key);
	if (!JSON_NODE_HOLDS_VALUE (n) || json_node_get_value_type (n) != G_TYPE_STRING)
		return sp_bad (error, key, "a string");
	*out = json_node_get_string (n);
	return !required || **out != '\0' ? TRUE : sp_bad (error, key, "given");
}

static inline gboolean
sp_num (JsonObject   *p,
        const gchar  *key,
        gdouble       min,
        gdouble       max,
        gdouble      *inout,
        GError      **error)
{
	JsonNode *n;
	gdouble   v;

	if (!sp_has (p, key))
		return TRUE;
	n = json_object_get_member (p, key);
	if (!JSON_NODE_HOLDS_VALUE (n) ||
	    (json_node_get_value_type (n) != G_TYPE_INT64 && json_node_get_value_type (n) != G_TYPE_DOUBLE))
		return sp_bad (error, key, "a number");
	v = json_node_get_double (n);
	if (!isfinite (v) || v < min || v > max)
	{
		g_autofree gchar *want = g_strdup_printf ("%g to %g", min, max);

		return sp_bad (error, key, want);
	}
	*inout = v;
	return TRUE;
}

static inline gboolean
sp_int (JsonObject   *p,
        const gchar  *key,
        gint          min,
        gint          max,
        gint         *inout,
        GError      **error)
{
	gdouble v = *inout;

	if (!sp_num (p, key, min, max, &v, error))
		return FALSE;
	*inout = (gint) floor (v);
	return TRUE;
}

/* "on" and "off" are as good: that is what one types at a shell */
static inline gboolean
sp_bool (JsonObject   *p,
         const gchar  *key,
         gboolean     *inout,
         GError      **error)
{
	JsonNode *n;

	if (!sp_has (p, key))
		return TRUE;
	n = json_object_get_member (p, key);
	if (JSON_NODE_HOLDS_VALUE (n) && json_node_get_value_type (n) == G_TYPE_STRING &&
	    (g_str_equal (json_node_get_string (n), "on") || g_str_equal (json_node_get_string (n), "off")))
	{
		*inout = g_str_equal (json_node_get_string (n), "on");
		return TRUE;
	}
	if (!JSON_NODE_HOLDS_VALUE (n) || json_node_get_value_type (n) != G_TYPE_BOOLEAN)
		return sp_bad (error, key, "true or false");
	*inout = json_node_get_boolean (n);
	return TRUE;
}

/* The nicks of an enum, for messages. */
static inline gchar *
sp_nicks (GType type)
{
	GEnumClass *klass = g_type_class_ref (type);
	GString    *s = g_string_new (NULL);
	guint       i;

	for (i = 0; i < klass->n_values; i++)
		g_string_append_printf (s, "%s%s", i == 0 ? "" : i + 1 == klass->n_values ? " or " : ", ",
		                        klass->values[i].value_nick);
	g_type_class_unref (klass);
	return g_string_free (s, FALSE);
}

static inline const gchar *
sp_nick (GType type,
         gint  value)
{
	GEnumClass  *klass = g_type_class_ref (type);
	GEnumValue  *v = g_enum_get_value (klass, value);
	const gchar *nick = v != NULL ? v->value_nick : "";

	g_type_class_unref (klass);
	return nick;
}

static inline gboolean
sp_enum (JsonObject   *p,
         const gchar  *key,
         GType         type,
         gint         *inout,
         GError      **error)
{
	const gchar *nick;
	GEnumClass  *klass;
	GEnumValue  *v;

	if (!sp_str (p, key, FALSE, &nick, error))
		return FALSE;
	if (nick == NULL)
		return TRUE;
	klass = g_type_class_ref (type);
	v = g_enum_get_value_by_nick (klass, nick);
	if (v != NULL)
		*inout = v->value;
	g_type_class_unref (klass);
	if (v == NULL)
	{
		g_autofree gchar *want = sp_nicks (type);

		return sp_bad (error, key, want);
	}
	return TRUE;
}

/* An array of exactly N numbers; *found tells whether it was there. */
static inline gboolean
sp_vec (JsonObject   *p,
        const gchar  *key,
        guint         n,
        gfloat       *out,
        gboolean     *found,
        GError      **error)
{
	JsonArray        *a;
	guint             i;
	g_autofree gchar *want = g_strdup_printf ("an array of %u numbers", n);

	if (found != NULL)
		*found = FALSE;
	if (!sp_has (p, key))
		return TRUE;
	if (!JSON_NODE_HOLDS_ARRAY (json_object_get_member (p, key)))
		return sp_bad (error, key, want);
	a = json_object_get_array_member (p, key);
	if (json_array_get_length (a) != n)
		return sp_bad (error, key, want);
	for (i = 0; i < n; i++)
	{
		JsonNode *e = json_array_get_element (a, i);
		gdouble   v;

		if (!JSON_NODE_HOLDS_VALUE (e) ||
		    (json_node_get_value_type (e) != G_TYPE_INT64 && json_node_get_value_type (e) != G_TYPE_DOUBLE))
			return sp_bad (error, key, want);
		v = json_node_get_double (e);
		if (!isfinite (v) || fabs (v) > 1e9)
			return sp_bad (error, key, want);
		out[i] = (gfloat) v;
	}
	if (found != NULL)
		*found = TRUE;
	return TRUE;
}

/* "#rrggbb", "#rrggbbaa" (the # may be missing) or [r, g, b(, a)] 0 to 255. */
static inline gboolean
sp_parse_color (JsonNode *n,
                GrlColor *out)
{
	guint8 c[4] = { 0, 0, 0, 255 };
	guint  i;

	if (JSON_NODE_HOLDS_VALUE (n) && json_node_get_value_type (n) == G_TYPE_STRING)
	{
		const gchar *s = json_node_get_string (n);
		gsize        len;

		if (*s == '#')
			s++;
		len = strlen (s);
		if (len != 6 && len != 8)
			return FALSE;
		for (i = 0; i < len; i++)
			if (!g_ascii_isxdigit (s[i]))
				return FALSE;
		for (i = 0; i < len / 2; i++)
			c[i] = (guint8) (g_ascii_xdigit_value (s[i * 2]) * 16 + g_ascii_xdigit_value (s[i * 2 + 1]));
	}
	else if (JSON_NODE_HOLDS_ARRAY (n))
	{
		JsonArray *a = json_node_get_array (n);
		guint      len = json_array_get_length (a);

		if (len != 3 && len != 4)
			return FALSE;
		for (i = 0; i < len; i++)
		{
			JsonNode *e = json_array_get_element (a, i);
			gdouble   v;

			if (!JSON_NODE_HOLDS_VALUE (e) ||
			    (json_node_get_value_type (e) != G_TYPE_INT64 && json_node_get_value_type (e) != G_TYPE_DOUBLE))
				return FALSE;
			v = json_node_get_double (e);
			if (!(v >= 0.0 && v <= 255.0))
				return FALSE;
			c[i] = (guint8) v;
		}
	}
	else
		return FALSE;
	out->r = c[0];
	out->g = c[1];
	out->b = c[2];
	out->a = c[3];
	return TRUE;
}

static inline gboolean
sp_color (JsonObject   *p,
          const gchar  *key,
          GrlColor     *inout,
          gboolean     *found,
          GError      **error)
{
	if (found != NULL)
		*found = FALSE;
	if (!sp_has (p, key))
		return TRUE;
	if (!sp_parse_color (json_object_get_member (p, key), inout))
		return sp_bad (error, key, "a colour: \"#rrggbb\", \"#rrggbbaa\" or [r, g, b, a] with 0 to 255");
	if (found != NULL)
		*found = TRUE;
	return TRUE;
}

static inline gchar *
sp_hex (const GrlColor *c)
{
	return c->a == 255 ? g_strdup_printf ("#%02x%02x%02x", c->r, c->g, c->b)
	                   : g_strdup_printf ("#%02x%02x%02x%02x", c->r, c->g, c->b, c->a);
}

/* A path made absolute against the project (the current directory without
 * one). */
static inline gchar *
sp_resolve (LrgEditorServer *server,
            const gchar     *path)
{
	const gchar *dir = lrg_editor_server_get_project_dir (server);

	return g_canonicalize_filename (path, g_path_is_absolute (path) ? NULL : dir);
}

/* An existing file. */
static inline gboolean
sp_in_file (LrgEditorServer  *server,
            JsonObject       *p,
            const gchar      *key,
            gboolean          required,
            gchar           **out,
            GError          **error)
{
	const gchar *path;

	*out = NULL;
	if (!sp_str (p, key, required, &path, error))
		return FALSE;
	if (path == NULL)
		return TRUE;
	*out = sp_resolve (server, path);
	if (!g_file_test (*out, G_FILE_TEST_IS_REGULAR))
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No file '%s'", *out);
		g_clear_pointer (out, g_free);
		return FALSE;
	}
	return TRUE;
}

static inline gboolean
sp_make_parent (const gchar  *path,
                GError      **error)
{
	g_autofree gchar *dir = g_path_get_dirname (path);

	if (g_mkdir_with_parents (dir, 0755) == 0)
		return TRUE;
	g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "Cannot create %s: %s", dir,
	             g_strerror (errno));
	return FALSE;
}

/* A file to write, with its folder made; EXTS is a NULL-terminated list of
 * the endings it may have. */
static inline gboolean
sp_out_file (LrgEditorServer     *server,
             JsonObject          *p,
             const gchar         *key,
             gboolean             required,
             const gchar *const  *exts,
             gchar              **out,
             GError             **error)
{
	const gchar *path;
	guint        i;

	*out = NULL;
	if (!sp_str (p, key, required, &path, error))
		return FALSE;
	if (path == NULL)
		return TRUE;
	for (i = 0; exts != NULL && exts[i] != NULL; i++)
	{
		gsize n = strlen (path), m = strlen (exts[i]);

		if (n > m && g_ascii_strcasecmp (path + n - m, exts[i]) == 0)
			break;
	}
	if (exts != NULL && exts[i] == NULL)
	{
		g_autofree gchar *list = g_strjoinv (" or ", (gchar **) exts);
		g_autofree gchar *want = g_strdup_printf ("a file name ending in %s", list);

		return sp_bad (error, key, want);
	}
	*out = sp_resolve (server, path);
	if (!g_file_test (*out, G_FILE_TEST_IS_DIR) && sp_make_parent (*out, error))
		return TRUE;
	if (error != NULL && *error == NULL)
		sp_bad (error, key, "a file, not a directory");
	g_clear_pointer (out, g_free);
	return FALSE;
}

static inline JsonNode *
sp_node (JsonObject *o)
{
	JsonNode *n = json_node_new (JSON_NODE_OBJECT);

	json_node_take_object (n, o);
	return n;
}

/* lrg-editor-server-studio.c: a job as job.status shows it, and the reply of
 * the methods that start one (NULL with @error from @local when there is
 * none). */
G_GNUC_INTERNAL JsonNode *     editor_job_to_json  (LrgEditorJob *job);
G_GNUC_INTERNAL JsonNode *     editor_job_reply    (LrgEditorJob *job, GError *local, GError **error);

/* lrg-editor-server-render.c: render.still and render.sequence; the Render
 * panel starts its jobs with these too.  editor_render_pump() draws the next
 * frame of a film that is made on the GPU; the application calls it once per
 * frame, outside BeginDrawing(). */
G_GNUC_INTERNAL LrgEditorJob * editor_render_start (LrgEditorServer *server, gboolean sequence, JsonObject *params,
                                                    GError **error);
G_GNUC_INTERNAL gboolean       editor_render_pump  (LrgEditor *editor);
/* Object data of an editor that is set: films drawn on the GPU go without ray
 * tracing (lrg_editor_app_set_ray_tracing()). */
#define EDITOR_NO_RAYS_KEY "lrg-editor-no-ray-tracing"
/* The window is about to close: stops a film made on the GPU. */
G_GNUC_INTERNAL void           editor_render_abort (LrgEditor *editor);

G_END_DECLS
