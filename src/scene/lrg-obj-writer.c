/* lrg-obj-writer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Wavefront OBJ and MTL output, and reading the geometry of an OBJ.
 */

#include "config.h"

#include <gio/gio.h>
#include <math.h>
#include <string.h>

#include "lrg-obj-writer.h"
#include "lrg-export-files-private.h"

/* Appends " x y z ..." with enough digits to read the same floats back. */
static void
append_floats (GString      *out,
               const gfloat *values,
               guint         n)
{
	gchar buffer[G_ASCII_DTOSTR_BUF_SIZE];
	guint i;

	for (i = 0; i < n; i++)
	{
		g_string_append_c (out, ' ');
		g_string_append (out, g_ascii_formatd (buffer, sizeof buffer, "%.9g", values[i]));
	}
}

static void
append_value (GString     *out,
              const gchar *key,
              gfloat       value)
{
	g_string_append (out, key);
	append_floats (out, &value, 1);
	g_string_append_c (out, '\n');
}

/* A name without white space, as statements end at the first one. */
static gchar *
plain_name (const gchar *name,
            const gchar *fallback,
            guint        index)
{
	gchar *out;
	gchar *p;

	if (name == NULL || *name == '\0')
		return g_strdup_printf ("%s_%u", fallback, index);
	out = g_strdup (name);
	for (p = out; *p != '\0'; p++)
		if (g_ascii_isspace (*p) || g_ascii_iscntrl (*p))
			*p = '_';
	return out;
}

/* A line of the OBJ that starts a note about a file written with it: the
 * checksum and the name follow. */
#define NOTE "# wrote sha256 "

static void
append_note (GString     *notes,
             const gchar *checksum,
             const gchar *name)
{
	if (checksum != NULL)
		g_string_append_printf (notes, NOTE "%s %s\n", checksum, name);
}

/* Reads the notes at the start of an OBJ that is there already: the files
 * that may be written again. */
static void
read_own_files (LrgExportFiles *files,
                const gchar    *path)
{
	g_autoptr(GFile)            file = g_file_new_for_path (path);
	g_autoptr(GFileInputStream) stream = NULL;
	g_autoptr(GDataInputStream) lines = NULL;

	if (!g_file_test (path, G_FILE_TEST_IS_REGULAR))
		return;
	stream = g_file_read (file, NULL, NULL);
	if (stream == NULL)
		return;
	lines = g_data_input_stream_new (G_INPUT_STREAM (stream));
	for (;;)
	{
		g_autofree gchar *line = g_data_input_stream_read_line (lines, NULL, NULL, NULL);
		gchar            *checksum;
		gchar            *name;

		if (line == NULL || line[0] != '#')
			break;
		if (!g_str_has_prefix (line, NOTE))
			continue;
		checksum = line + strlen (NOTE);
		name = strchr (checksum, ' ');
		if (name == NULL)
			continue;
		*name++ = '\0';
		_lrg_export_files_add_own (files, name, checksum);
	}
}

/* Whether a statement can name a file without quotes, which MTL lacks. */
static gboolean
is_one_word (const gchar *name)
{
	for (; *name != '\0'; name++)
		if (g_ascii_isspace (*name) || g_ascii_iscntrl (*name) || *name == '#')
			return FALSE;
	return TRUE;
}

/* The textures of a material that the export reads must survive it. */
static void
keep_sources (LrgExportFiles *files,
              LrgMaterial    *material)
{
	static const LrgMaterialSlot slots[3] = {
		LRG_MATERIAL_SLOT_ALBEDO, LRG_MATERIAL_SLOT_NORMAL, LRG_MATERIAL_SLOT_EMISSION
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (slots); i++)
	{
		const gchar      *ref = lrg_material_get_texture_ref (material, slots[i]);
		g_autofree gchar *source = ref != NULL && *ref != '\0' ? lrg_material_resolve_reference (material, ref) : NULL;

		if (source != NULL)
			g_free (_lrg_export_files_add_source (files, source));
	}
}

/* Names a texture in the MTL: where it is, when that is next to it, else a
 * copy. */
static gboolean
append_map (GString          *out,
            GString          *notes,
            LrgExportFiles   *files,
            const gchar      *key,
            LrgMaterial      *material,
            LrgMaterialSlot   slot,
            const gchar      *map_name,
            const gchar      *stem,
            guint             index,
            GError          **error)
{
	const gchar      *ref = lrg_material_get_texture_ref (material, slot);
	const gchar      *dot;
	g_autofree gchar *source = NULL;
	g_autofree gchar *target = NULL;
	g_autofree gchar *base = NULL;
	g_autofree gchar *checksum = NULL;
	g_autofree gchar *data = NULL;
	gsize             size = 0;

	if (ref == NULL || *ref == '\0')
		return TRUE;
	source = lrg_material_resolve_reference (material, ref);
	if (source == NULL)
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING,
		             "The texture '%s' was not found", ref);
		return FALSE;
	}
	if (!g_file_get_contents (source, &data, &size, error))
		return FALSE;
	target = _lrg_export_files_add_source (files, source);
	if (target == NULL || !is_one_word (target))
	{
		g_autofree gchar *numbered = g_strdup_printf ("%s_%u_%s", stem, index, map_name);

		base = g_path_get_basename (source);
		dot = strrchr (base, '.');
		g_free (target);
		target = _lrg_export_files_place (files, numbered, dot != NULL ? dot : "", data, size, &checksum, error);
		if (target == NULL)
			return FALSE;
		append_note (notes, checksum, target);
	}
	g_string_append_printf (out, "%s %s\n", key, target);
	return TRUE;
}

static gboolean
append_material (GString         *out,
                 GString         *notes,
                 LrgExportFiles  *files,
                 LrgMaterial     *material,
                 const gchar     *stem,
                 guint            index,
                 GError         **error)
{
	gfloat color[4];
	gfloat emission[3];
	gfloat metallic = lrg_material_get_metallic (material);
	gfloat roughness = lrg_material_get_roughness (material);
	gfloat strength = lrg_material_get_emission_strength (material);
	gfloat specular[3];
	guint  i;

	lrg_material_get_base_color (material, color);
	lrg_material_get_emission_color (material, emission);
	for (i = 0; i < 3; i++)
	{
		specular[i] = 0.04f + (color[i] - 0.04f) * metallic;
		emission[i] *= strength;
	}
	g_string_append (out, "Ka 0 0 0\nKd");
	append_floats (out, color, 3);
	g_string_append (out, "\nKs");
	append_floats (out, specular, 3);
	g_string_append (out, "\nKe");
	append_floats (out, emission, 3);
	g_string_append_c (out, '\n');
	/* Blinn-Phong exponent of the same highlight size */
	append_value (out, "Ns", CLAMP (2.0f / powf (MAX (roughness, 0.05f), 4.0f) - 2.0f, 0.0f, 1000.0f));
	append_value (out, "d", color[3]);
	append_value (out, "Pr", roughness);
	append_value (out, "Pm", metallic);
	g_string_append (out, lrg_material_get_shading_model (material) == LRG_SHADING_MODEL_UNLIT
	                      ? "illum 0\n" : "illum 2\n");

	return append_map (out, notes, files, "map_Kd", material, LRG_MATERIAL_SLOT_ALBEDO, "albedo", stem, index,
	                   error) &&
	       append_map (out, notes, files, "norm", material, LRG_MATERIAL_SLOT_NORMAL, "normal", stem, index,
	                   error) &&
	       append_map (out, notes, files, "map_Ke", material, LRG_MATERIAL_SLOT_EMISSION, "emission", stem, index,
	                   error);
}

gboolean
lrg_mesh_data_save_obj (const LrgMeshData  *self,
                        const gchar        *path,
                        LrgMaterial       **materials,
                        guint               n_materials,
                        GError            **error)
{
	g_autoptr(GString)   obj = NULL;
	g_autoptr(GString)   mtl = NULL;
	g_autoptr(GString)   notes = NULL;
	g_autoptr(LrgExportFiles) files = NULL;
	g_autofree gchar    *stem = NULL;
	g_autofree gchar    *mtl_name = NULL;
	g_autofree gchar    *mtl_checksum = NULL;
	g_auto(GStrv)        names = NULL;
	g_autoptr(GHashTable) taken = NULL;
	const gfloat        *positions;
	const gfloat        *normals;
	const gfloat        *uvs;
	const gfloat        *colors;
	const guint32       *indices;
	guint                n_vertices;
	guint                n_slots;
	guint                i;
	guint                k;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (n_materials == 0 || materials != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (lrg_mesh_data_get_n_triangles (self) == 0)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
		                     "The mesh has no triangles");
		return FALSE;
	}
	if (!lrg_mesh_data_validate (self, error))
		return FALSE;

	stem = g_path_get_basename (path);
	if (strlen (stem) > 4 && g_ascii_strcasecmp (stem + strlen (stem) - 4, ".obj") == 0)
		stem[strlen (stem) - 4] = '\0';
	files = _lrg_export_files_new (path);
	read_own_files (files, path);
	for (i = 0; i < n_materials; i++)
		if (materials[i] != NULL)
			keep_sources (files, materials[i]);

	/* the materials, with names nobody else has */
	n_slots = lrg_mesh_data_get_n_material_slots (self);
	names = g_new0 (gchar *, (gsize) n_slots + 1);
	taken = g_hash_table_new (g_str_hash, g_str_equal);
	mtl = g_string_new ("# libregnum " LRG_VERSION_STRING "\n");
	notes = g_string_new (NULL);
	for (i = 0; i < n_slots; i++)
	{
		g_autoptr(LrgMaterial)  plain = NULL;
		LrgMaterial            *material = i < n_materials ? materials[i] : NULL;
		const gchar            *name = lrg_mesh_data_get_material_slot_name (self, i);

		if (material == NULL)
			material = plain = lrg_material_new ();
		else if (lrg_material_get_name (material) != NULL && *lrg_material_get_name (material) != '\0')
			name = lrg_material_get_name (material);
		names[i] = plain_name (name, "material", i);
		for (k = i; g_hash_table_contains (taken, names[i]); k++)
		{
			gchar *unique = g_strdup_printf ("%s_%u", names[i], k);

			g_free (names[i]);
			names[i] = unique;
		}
		g_hash_table_add (taken, names[i]);
		g_string_append_printf (mtl, "\nnewmtl %s\n", names[i]);
		if (!append_material (mtl, notes, files, material, stem, i, error))
			return FALSE;
	}

	mtl_name = _lrg_export_files_place (files, stem, ".mtl", mtl->str, mtl->len, &mtl_checksum, error);
	if (mtl_name == NULL)
		return FALSE;
	append_note (notes, mtl_checksum, mtl_name);
	obj = g_string_new ("# libregnum " LRG_VERSION_STRING "\n");
	g_string_append_len (obj, notes->str, (gssize) notes->len);
	g_string_append_printf (obj, "mtllib %s\n", mtl_name);
	n_vertices = lrg_mesh_data_get_n_vertices (self);
	positions = lrg_mesh_data_get_positions (self, NULL);
	normals = lrg_mesh_data_get_normals (self, NULL);
	uvs = lrg_mesh_data_get_uvs (self, NULL);
	colors = lrg_mesh_data_get_colors (self, NULL);
	indices = lrg_mesh_data_get_indices (self, NULL);
	for (i = 0; i < n_vertices; i++)
	{
		g_string_append_c (obj, 'v');
		append_floats (obj, positions + (gsize) i * 3, 3);
		if (colors != NULL)
		{
			gfloat shown[4];

			lrg_mesh_data_color_to_srgb (colors + (gsize) i * 4, shown);
			append_floats (obj, shown, 3);
		}
		g_string_append_c (obj, '\n');
	}
	for (i = 0; uvs != NULL && i < n_vertices; i++)
	{
		gfloat uv[2];

		/* OBJ counts v from the last row of the image */
		uv[0] = uvs[(gsize) i * 2];
		uv[1] = 1.0f - uvs[(gsize) i * 2 + 1];
		g_string_append (obj, "vt");
		append_floats (obj, uv, 2);
		g_string_append_c (obj, '\n');
	}
	for (i = 0; normals != NULL && i < n_vertices; i++)
	{
		g_string_append (obj, "vn");
		append_floats (obj, normals + (gsize) i * 3, 3);
		g_string_append_c (obj, '\n');
	}
	if (normals == NULL)
		g_string_append (obj, lrg_mesh_data_get_smooth (self) ? "s 1\n" : "s off\n");

	for (i = 0; i < lrg_mesh_data_get_n_submeshes (self); i++)
	{
		const gchar      *name = NULL;
		g_autofree gchar *group = NULL;
		guint             slot = 0;
		gsize             first = 0;
		gsize             count = 0;
		gsize             t;

		lrg_mesh_data_get_submesh (self, i, &name, &slot, &first, &count);
		if (count == 0)
			continue;
		group = plain_name (name, "part", i);
		g_string_append_printf (obj, "g %s\nusemtl %s\n", group, names[slot]);
		for (t = first; t < first + count; t += 3)
		{
			g_string_append_c (obj, 'f');
			for (k = 0; k < 3; k++)
			{
				guint v = indices[t + k] + 1;

				if (uvs != NULL && normals != NULL)
					g_string_append_printf (obj, " %u/%u/%u", v, v, v);
				else if (uvs != NULL)
					g_string_append_printf (obj, " %u/%u", v, v);
				else if (normals != NULL)
					g_string_append_printf (obj, " %u//%u", v, v);
				else
					g_string_append_printf (obj, " %u", v);
			}
			g_string_append_c (obj, '\n');
		}
	}
	return g_file_set_contents (path, obj->str, (gssize) obj->len, error);
}

/* ==========================================================================
 * Reading
 * ========================================================================== */

typedef struct
{
	GArray      *v;           /* 7 floats: position, linear RGBA */
	GArray      *vt;          /* 2 */
	GArray      *vn;          /* 3 */
	GHashTable  *corners;     /* "v/vt/vn" as three numbers -> vertex + 1 */
	GHashTable  *slots;       /* material name -> slot */
	LrgMeshData *mesh;
	gchar       *group;
	guint        slot;
	gboolean     colored;
	gboolean     open;        /* a submesh takes the next face */
} ObjReader;

typedef struct
{
	gint v;
	gint vt;
	gint vn;
} ObjCorner;

static guint
corner_hash (gconstpointer key)
{
	const ObjCorner *c = key;

	return (guint) c->v * 73856093u ^ (guint) c->vt * 19349663u ^ (guint) c->vn * 83492791u;
}

static gboolean
corner_equal (gconstpointer a,
              gconstpointer b)
{
	return memcmp (a, b, sizeof (ObjCorner)) == 0;
}

/* Reads up to @most finite numbers; how many there were. */
static guint
read_floats (const gchar *text,
             gfloat      *out,
             guint        most)
{
	guint n = 0;

	while (n < most)
	{
		gchar   *end = NULL;
		gdouble  value = g_ascii_strtod (text, &end);

		if (end == text || !isfinite ((gfloat) value))
			break;
		out[n++] = (gfloat) value;
		text = end;
	}
	return n;
}

/* One number of a face: from 1, or from the end when negative; 0 none. */
static gboolean
read_index (const gchar **text,
            guint         count,
            gint         *out)
{
	gchar  *end = NULL;
	gint64  value;

	*out = 0;
	/* strtoll would skip white space and take the next corner's number */
	if (**text != '-' && **text != '+' && !g_ascii_isdigit (**text))
		return TRUE;
	value = g_ascii_strtoll (*text, &end, 10);
	if (end == *text)
		return TRUE;
	*text = end;
	if (value < 0)
		value += (gint64) count + 1;
	if (value < 1 || value > (gint64) count)
		return FALSE;
	*out = (gint) value;
	return TRUE;
}

/* The vertex of a corner "v", "v/vt", "v//vn" or "v/vt/vn". */
static gboolean
read_corner (ObjReader    *r,
             const gchar **text,
             guint32      *out)
{
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	static const gfloat origin[2] = { 0.0f, 0.0f };
	ObjCorner           corner = { 0, 0, 0 };
	const gfloat       *p;
	gpointer            known;

	if (!read_index (text, r->v->len, &corner.v) || corner.v == 0)
		return FALSE;
	if (**text == '/')
	{
		(*text)++;
		if (!read_index (text, r->vt->len, &corner.vt))
			return FALSE;
		if (**text == '/')
		{
			(*text)++;
			if (!read_index (text, r->vn->len, &corner.vn))
				return FALSE;
		}
	}
	if (**text != '\0' && !g_ascii_isspace (**text))
		return FALSE;
	known = g_hash_table_lookup (r->corners, &corner);
	if (known != NULL)
	{
		*out = GPOINTER_TO_UINT (known) - 1u;
		return TRUE;
	}
	p = (const gfloat *) (gconstpointer) r->v->data + (gsize) (corner.v - 1) * 7;
	*out = lrg_mesh_data_add_vertex (r->mesh, p[0], p[1], p[2]);
	if (r->vt->len > 0)
		lrg_mesh_data_set_vertex (r->mesh, LRG_MESH_ATTRIBUTE_UV, *out, corner.vt > 0 ?
		                          (const gfloat *) (gconstpointer) r->vt->data + (gsize) (corner.vt - 1) * 2 : origin);
	if (r->vn->len > 0)
		lrg_mesh_data_set_vertex (r->mesh, LRG_MESH_ATTRIBUTE_NORMAL, *out, corner.vn > 0 ?
		                          (const gfloat *) (gconstpointer) r->vn->data + (gsize) (corner.vn - 1) * 3 : up);
	if (r->colored)
		lrg_mesh_data_set_vertex (r->mesh, LRG_MESH_ATTRIBUTE_COLOR, *out, p + 3);
	g_hash_table_insert (r->corners, g_memdup2 (&corner, sizeof corner), GUINT_TO_POINTER (*out + 1u));
	return TRUE;
}

static gboolean
read_face (ObjReader   *r,
           const gchar *text)
{
	guint32 fan[2] = { 0, 0 };
	guint32 at = 0;
	guint   n = 0;

	for (;;)
	{
		while (g_ascii_isspace (*text))
			text++;
		if (*text == '\0')
			break;
		if (!read_corner (r, &text, &at))
			return FALSE;
		if (n >= 2)
		{
			if (!r->open)
			{
				lrg_mesh_data_begin_submesh (r->mesh, r->group, r->slot);
				r->open = TRUE;
			}
			lrg_mesh_data_add_triangle (r->mesh, fan[0], fan[1], at);
		}
		if (n == 0)
			fan[0] = at;
		else
			fan[1] = at;
		n++;
	}
	return n >= 3;
}

static gboolean
read_line (ObjReader *r,
           gchar     *line,
           gboolean  *smooth_known)
{
	gchar *rest;

	line = g_strstrip (line);
	for (rest = line; *rest != '\0' && !g_ascii_isspace (*rest); rest++)
		;
	if (*rest != '\0')
		*rest++ = '\0';
	rest = g_strchug (rest);
	/* a comment may follow a statement; in a name '#' is a letter */
	if (strcmp (line, "f") == 0 || strcmp (line, "s") == 0)
	{
		gchar *comment = strchr (rest, '#');

		if (comment != NULL)
			*comment = '\0';
		g_strchomp (rest);
	}
	if (strcmp (line, "v") == 0)
	{
		gfloat p[7] = { 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f };
		guint  n = read_floats (rest, p, 6);

		if (n < 3)
			return FALSE;
		if (n < 6)
			p[3] = p[4] = p[5] = 1.0f;      /* a fourth number is a weight */
		else
		{
			gfloat srgb[4];

			memcpy (srgb, p + 3, sizeof srgb);
			lrg_mesh_data_color_from_srgb (srgb, p + 3);
			r->colored = TRUE;
		}
		g_array_append_vals (r->v, p, 1);
	}
	else if (strcmp (line, "vt") == 0)
	{
		gfloat uv[2] = { 0.0f, 0.0f };

		if (read_floats (rest, uv, 2) < 1)
			return FALSE;
		uv[1] = 1.0f - uv[1];
		g_array_append_vals (r->vt, uv, 1);
	}
	else if (strcmp (line, "vn") == 0)
	{
		gfloat n[3];
		gfloat length;

		if (read_floats (rest, n, 3) < 3)
			return FALSE;
		length = sqrtf (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
		if (length > 0.0f && isfinite (length))
		{
			n[0] /= length;
			n[1] /= length;
			n[2] /= length;
		}
		else
		{
			n[0] = n[2] = 0.0f;
			n[1] = 1.0f;
		}
		g_array_append_vals (r->vn, n, 1);
	}
	else if (strcmp (line, "f") == 0)
		return read_face (r, rest);
	else if (strcmp (line, "g") == 0 || strcmp (line, "o") == 0)
	{
		g_free (r->group);
		r->group = g_utf8_make_valid (rest, -1);
		r->open = FALSE;
	}
	else if (strcmp (line, "usemtl") == 0)
	{
		g_autofree gchar *name = g_utf8_make_valid (rest, -1);
		gpointer          slot = NULL;

		if (!g_hash_table_lookup_extended (r->slots, name, NULL, &slot))
		{
			slot = GUINT_TO_POINTER (g_hash_table_size (r->slots));
			lrg_mesh_data_set_material_slot_name (r->mesh, GPOINTER_TO_UINT (slot), name);
			g_hash_table_insert (r->slots, g_steal_pointer (&name), slot);
		}
		r->slot = GPOINTER_TO_UINT (slot);
		r->open = FALSE;
	}
	else if (strcmp (line, "s") == 0 && !*smooth_known)
	{
		lrg_mesh_data_set_smooth (r->mesh, strcmp (rest, "off") != 0 && strcmp (rest, "0") != 0);
		*smooth_known = TRUE;
	}
	return TRUE;
}

LrgMeshData *
lrg_mesh_data_new_from_obj (const gchar  *path,
                            GError      **error)
{
	g_autofree gchar *text = NULL;
	ObjReader         r;
	LrgMeshData      *mesh = NULL;
	gchar            *line;
	gboolean          smooth_known = FALSE;
	gboolean          good = TRUE;
	guint             number = 0;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &text, NULL, error))
		return NULL;
	memset (&r, 0, sizeof r);
	r.v = g_array_new (FALSE, FALSE, 7 * sizeof (gfloat));
	r.vt = g_array_new (FALSE, FALSE, 2 * sizeof (gfloat));
	r.vn = g_array_new (FALSE, FALSE, 3 * sizeof (gfloat));
	r.corners = g_hash_table_new_full (corner_hash, corner_equal, g_free, NULL);
	r.slots = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	r.mesh = lrg_mesh_data_new ();
	lrg_mesh_data_set_smooth (r.mesh, TRUE);

	for (line = text; line != NULL && good;)
	{
		gchar *end = strchr (line, '\n');

		/* a backslash joins the next line */
		while (end != NULL && ((end > line && end[-1] == '\\') || (end - line >= 2 && end[-1] == '\r' && end[-2] == '\\')))
		{
			gchar *back = end[-1] == '\r' ? end - 2 : end - 1;

			memset (back, ' ', (gsize) (end - back) + 1u);
			end = strchr (end, '\n');
			number++;
		}
		if (end != NULL)
			*end = '\0';
		number++;
		if (*line != '#')
			good = read_line (&r, line, &smooth_known);
		line = end != NULL ? end + 1 : NULL;
	}
	if (!good)
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID, "%s:%u: a broken line", path, number);
	else if (lrg_mesh_data_get_n_triangles (r.mesh) == 0)
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY, "%s has no faces", path);
	else
		mesh = g_steal_pointer (&r.mesh);
	g_clear_pointer (&r.mesh, lrg_mesh_data_free);
	g_array_unref (r.v);
	g_array_unref (r.vt);
	g_array_unref (r.vn);
	g_hash_table_unref (r.corners);
	g_hash_table_unref (r.slots);
	g_free (r.group);
	return mesh;
}
