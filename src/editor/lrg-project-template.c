/* lrg-project-template.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"
#include "lrg-project-template.h"

#include <string.h>

static const LrgProjectTemplateInfo templates[] = {
	{ "empty", "Empty", "A project with one level and an asset directory" },
	{ "mod", "Mod", "An empty project plus a script mod" },
	{ "air", "Room With Air", "A furnished room in which sound, wind, smoke and shots go as they do in life" }
};

GQuark
lrg_project_template_error_quark (void)
{
	return g_quark_from_static_string ("lrg-project-template-error");
}

guint
lrg_project_template_count (void)
{
	return G_N_ELEMENTS (templates);
}

const LrgProjectTemplateInfo *
lrg_project_template_get (guint index)
{
	if (index >= G_N_ELEMENTS (templates))
		return NULL;
	return &templates[index];
}

static gboolean
write_text (const gchar  *path,
            const gchar  *text,
            GError      **error)
{
	g_autofree gchar *parent = NULL;

	parent = g_path_get_dirname (path);
	if (g_mkdir_with_parents (parent, 0755) != 0)
	{
		g_set_error (error, LRG_PROJECT_TEMPLATE_ERROR, LRG_PROJECT_TEMPLATE_ERROR_FAILED,
		             "Could not create '%s'", parent);
		return FALSE;
	}
	return g_file_set_contents (path, text, -1, error);
}

static gchar *
yaml_name (const gchar *name)
{
	GString *s;
	const gchar *p;

	s = g_string_new ("");
	for (p = name; *p != '\0'; p++)
	{
		if (*p == '"' || *p == '\\')
			g_string_append_c (s, '\\');
		g_string_append_c (s, *p);
	}
	return g_string_free (s, FALSE);
}

static void
add_box (GString     *s,
         guint        number,
         const gchar *name,
         gdouble      x,
         gdouble      y,
         gdouble      z,
         gdouble      w,
         gdouble      h,
         gdouble      d,
         const gchar *color,
         const gchar *material)
{
	const gdouble at[3] = { x, y, z };
	const gdouble size[3] = { w, h, d };
	gchar         v[9][G_ASCII_DTOSTR_BUF_SIZE];
	guint         i;

	/* a comma for a point would be another list */
	for (i = 0; i < 3; i++)
	{
		g_ascii_formatd (v[i], sizeof v[i], "%g", at[i]);
		g_ascii_formatd (v[3 + i], sizeof v[3 + i], "%g", size[i]);
		g_ascii_formatd (v[6 + i], sizeof v[6 + i], "%g", 0.5 * size[i]);
	}
	g_string_append_printf (s,
		"  - name: %s\n"
		"    guid: 00000000-0000-4000-8000-0000000001%02u\n"
		"    transform: {location: [%s, %s, %s]}\n"
		"    visual: {kind: primitive, primitive: cube, material: {color: [%s, 1.0]}, params: {size_x: %s, size_y: %s, size_z: %s}}\n"
		"    physics: {body: static, shapes: [{kind: box, half_extents: [%s, %s, %s]}]}\n"
		"    components: [{type: air-surface3d, props: {material: %s}}]\n",
		name, number, v[0], v[1], v[2], color, v[3], v[4], v[5], v[6], v[7], v[8], material);
}

/* A room of 5 x 2.5 x 4 m with an open door and what makes it quiet, somebody who
 * listens, and a gun, a smouldering ashtray and a vent to begin with. */
static gchar *
air_level (void)
{
	GString *s = g_string_new (
		"type: level\n"
		"name: main\n"
		"default_view: 3d\n"
		"nodes:\n"
		"  - name: Air\n"
		"    guid: 00000000-0000-4000-8000-000000000001\n"
		"    transform: {location: [2.5, -0.5, 2]}\n"
		"    components: [{type: air3d, props: {quality: medium, size-x: 12, size-y: 5, size-z: 11, wind-speed: 3, microphone: phone}}]\n"
		"  - name: Sun\n"
		"    guid: 00000000-0000-4000-8000-000000000002\n"
		"    transform: {rotation: [-0.9, 0.7, 0]}\n"
		"    visual: {kind: light, params: {light_type: directional, cast_shadows: true, intensity: 1.0}}\n"
		"  - name: Camera\n"
		"    guid: 00000000-0000-4000-8000-000000000003\n"
		"    transform: {location: [4.2, 1.6, 3.4], rotation: [-0.1, 0.8, 0]}\n"
		"    visual: {kind: camera, params: {fov: 70}}\n"
		"    components: [{type: audio-listener}]\n"
		"  - name: Gun\n"
		"    guid: 00000000-0000-4000-8000-000000000004\n"
		"    transform: {location: [3.5, 1.4, 2], rotation: [0, 1.5708, 0]}\n"
		"    components: [{type: air-gun3d, props: {profile: pistol-9mm, spread: 0.3}}]\n"
		"  - name: Ashtray\n"
		"    guid: 00000000-0000-4000-8000-000000000005\n"
		"    transform: {location: [1.6, 0.85, 1.5]}\n"
		"    components: [{type: air-smoke3d, props: {soot: 0.05, watts: 20, radius: 0.03}}]\n"
		"  - name: Vent\n"
		"    guid: 00000000-0000-4000-8000-000000000006\n"
		"    transform: {location: [0.1, 2.2, 2], rotation: [0, -1.5708, 0]}\n"
		"    components: [{type: air-vent3d, props: {kind: exhaust, flow: 0.03, pressure: 30, radius: 0.05}}]\n");

	add_box (s, 1, "Ground", 2.5, -0.35, 2, 40, 0.3, 40, "0.3, 0.36, 0.2", "grass");
	add_box (s, 2, "Floor", 2.5, -0.1, 2, 5.4, 0.2, 4.4, "0.45, 0.31, 0.2", "wood-floor");
	add_box (s, 3, "Ceiling", 2.5, 2.6, 2, 5.4, 0.2, 4.4, "0.8, 0.8, 0.78", "plaster");
	add_box (s, 4, "Wall W", -0.1, 1.25, 2, 0.2, 2.5, 4.4, "0.5, 0.25, 0.18", "brick");
	add_box (s, 5, "Wall N", 2.5, 1.25, -0.1, 5, 2.5, 0.2, "0.5, 0.25, 0.18", "brick");
	add_box (s, 6, "Wall S", 2.5, 1.25, 4.1, 5, 2.5, 0.2, "0.5, 0.25, 0.18", "brick");
	add_box (s, 7, "Wall E, left of the door", 5.1, 1.25, 0.65, 0.2, 2.5, 1.7, "0.5, 0.25, 0.18", "brick");
	add_box (s, 8, "Wall E, right of the door", 5.1, 1.25, 3.35, 0.2, 2.5, 1.7, "0.5, 0.25, 0.18", "brick");
	add_box (s, 9, "Wall E, over the door", 5.1, 2.25, 2, 0.2, 0.5, 1, "0.5, 0.25, 0.18", "brick");
	add_box (s, 10, "Carpet", 2.4, 0.01, 2, 4, 0.02, 3, "0.45, 0.2, 0.22", "carpet");
	add_box (s, 11, "Curtain", 2.5, 1.3, 0.08, 3.6, 2.3, 0.08, "0.3, 0.36, 0.5", "curtain");
	add_box (s, 12, "Table", 1.6, 0.4, 1.5, 1.2, 0.8, 0.7, "0.4, 0.27, 0.16", "wood");
	return g_string_free (s, FALSE);
}

gboolean
lrg_project_template_instantiate (const gchar  *id,
                                  const gchar  *dest,
                                  const gchar  *name,
                                  GError      **error)
{
	g_autofree gchar *manifest = NULL;
	g_autofree gchar *manifest_path = NULL;
	g_autofree gchar *level_path = NULL;
	g_autofree gchar *assets = NULL;
	g_autofree gchar *escaped = NULL;
	g_autofree gchar *air = NULL;
	gboolean          mod;
	const gchar      *use_name;

	g_return_val_if_fail (dest != NULL, FALSE);
	if (id == NULL || (!g_str_equal (id, "empty") && !g_str_equal (id, "mod") && !g_str_equal (id, "air")))
	{
		g_set_error (error, LRG_PROJECT_TEMPLATE_ERROR, LRG_PROJECT_TEMPLATE_ERROR_UNKNOWN,
		             "Unknown template '%s'", (id != NULL) ? id : "(null)");
		return FALSE;
	}
	manifest_path = g_build_filename (dest, "project.ryaml", NULL);
	if (g_file_test (manifest_path, G_FILE_TEST_EXISTS))
	{
		g_set_error (error, LRG_PROJECT_TEMPLATE_ERROR, LRG_PROJECT_TEMPLATE_ERROR_EXISTS,
		             "'%s' already contains a project", dest);
		return FALSE;
	}
	use_name = (name != NULL && name[0] != '\0') ? name : "Game";
	escaped = yaml_name (use_name);
	manifest = g_strdup_printf (
		"project:\n"
		"  name: \"%s\"\n"
		"  default_level: levels/main.rlevel\n"
		"  game_output: build/game.so\n"
		"  scripts_dir: scripts\n"
		"  asset_dirs:\n"
		"    - assets\n"
		"autoloads: []\n"
		"settings:\n"
		"  width: \"1280\"\n"
		"  height: \"720\"\n"
		"platforms:\n"
		"  linux:\n"
		"    fullscreen: \"false\"\n"
		"steam:\n"
		"  app-id: \"0\"\n"
		"  achievements: \"false\"\n",
		escaped);
	if (!write_text (manifest_path, manifest, error))
		return FALSE;
	if (g_str_equal (id, "air"))
		air = air_level ();
	level_path = g_build_filename (dest, "levels", "main.rlevel", NULL);
	if (!write_text (level_path, air != NULL ? air :
	                 "type: level\n"
	                 "name: main\n"
	                 "default_view: 3d\n"
	                 "nodes:\n"
	                 "  - name: Root\n"
	                 "    guid: 00000000-0000-4000-8000-000000000001\n",
	                 error))
		return FALSE;
	assets = g_build_filename (dest, "assets", NULL);
	if (g_mkdir_with_parents (assets, 0755) != 0)
	{
		g_set_error_literal (error, LRG_PROJECT_TEMPLATE_ERROR, LRG_PROJECT_TEMPLATE_ERROR_FAILED,
		                     "Could not create the asset directory");
		return FALSE;
	}
	mod = g_str_equal (id, "mod");
	if (mod)
	{
		g_autofree gchar *mod_yaml = NULL;
		g_autofree gchar *script = NULL;

		mod_yaml = g_build_filename (dest, "mods", "example", "mod.yaml", NULL);
		script = g_build_filename (dest, "mods", "example", "mod.lua", NULL);
		if (!write_text (mod_yaml,
		                 "id: example\n"
		                 "name: Example\n"
		                 "version: 1.0.0\n"
		                 "type: script\n"
		                 "priority: normal\n"
		                 "entry_point: mod.lua\n",
		                 error))
			return FALSE;
		if (!write_text (script, "-- example mod\nreturn true\n", error))
			return FALSE;
	}
	return TRUE;
}
