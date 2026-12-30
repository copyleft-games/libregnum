/* lrg-landscape-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLandscapeComponent: what is drawn is chosen once a frame, when the
 * render items are collected.
 *
 * - The ground is a quadtree of squares that share one mesh of 32 by 32
 *   cells; the vertex stage takes the heights from a texture and lets a
 *   square turn into its coarser parent before it is replaced by it.
 * - Grass is made by the vertex stage alone, in three rings around the eye,
 *   from the number of a tuft.
 * - Plants lie in squares of 128 units.  Near ones are meshes in two or three
 *   details, the others impostors: one draw for all of them.
 *
 * Everything a frame draws lies in one buffer of instances, which the shadow
 * maps, the depth prepass and the picture all read.
 */

#include "config.h"

#include <raylib.h>
#include <rlgl.h>

#include "lrg-landscape-component-private.h"
#include "lrg-landscape-private.h"
#include "lrg-landscape-glsl-private.h"
#include "../graphics/lrg-gpu-thread-private.h"
#include "../graphics/lrg-draw-cull-private.h"
#include "../graphics/lrg-light-set.h"
#include "../graphics/lrg-light-set-private.h"
#include "../graphics/lrg-material.h"
#include "../graphics/lrg-ray-glsl-private.h"
#include "../graphics/lrg-shader-asset.h"
#include "../weather/lrg-cloud-layer.h"
#include "../weather/lrg-ground-overlay.h"
#include "../world3d/lrg-item-shader-private.h"
#include "../world3d/lrg-render-quality.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "../world3d/lrg-world3d-renderer-private.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "../ground/lrg-ground-renderer.h"

/* the ground */
#define NODE_CELLS (32)
#define NODE_LEVELS (10)       /* at least; larger lands have more */
#define NODE_SMALLEST (NODE_CELLS * LAND_NEAR_CELL)
#define NODE_RANGE (2.7f)      /* a square is as fine as itself up to so many of its sizes */

#define N_RINGS (3)
#define PATCH_TUFTS (20)

#define MAX_LAYERS (32)        /* impostors: every individual of every tree */
#define FRAME_SIZE (256)       /* of one of its pictures */

/* Seconds after which everything that moves is where it started: 1810 turns of
 * the slowest wave, sin (0.1 t), and four periods of the noise in a brook, so
 * nothing jumps when time starts again. */
#define TIME_PERIOD (11372.5654f)
#define CLOUD_SPEED (2.5f)     /* they are faster than what blows through the grass */
#define WIND_LEAN (0.1f)       /* how far a unit of wind leans grass and leaves */

#define FADE_BAND (0.12f)      /* of a distance, where two details mix */

/* ==========================================================================
 * What rlgl does not have
 * ========================================================================== */

typedef struct
{
	gboolean ready;
	void (*gen_textures) (gint n, guint *ids);
	void (*bind_texture) (guint target, guint id);
	void (*tex_image_2d) (guint target, gint level, gint internal, gint w, gint h, gint border, guint format, guint type,
	                      gconstpointer pixels);
	void (*tex_image_3d) (guint target, gint level, gint internal, gint w, gint h, gint d, gint border, guint format,
	                      guint type, gconstpointer pixels);
	void (*tex_parameter) (guint target, guint name, gint value);
	void (*tex_parameter_f) (guint target, guint name, gfloat value);
	void (*generate_mipmap) (guint target);
	void (*copy_tex_3d) (guint target, gint level, gint x, gint y, gint z, gint from_x, gint from_y, gint w, gint h);
	void (*buffer_data) (guint target, gssize size, gconstpointer data, guint usage);
	void (*get_uniform) (guint program, gint location, gfloat *out);
} LandGl;

static LandGl gl;

#define GL_TEXTURE_2D (0x0DE1)
#define GL_TEXTURE_2D_ARRAY (0x8C1A)
#define GL_RGBA (0x1908)
#define GL_RGBA8 (0x8058)
#define GL_RG (0x8227)
#define GL_RG32F (0x8230)
#define GL_RED (0x1903)
#define GL_R32F (0x822E)
#define GL_FLOAT (0x1406)
#define GL_UNSIGNED_BYTE (0x1401)
#define GL_TEXTURE_MIN_FILTER (0x2801)
#define GL_TEXTURE_MAG_FILTER (0x2800)
#define GL_TEXTURE_WRAP_S (0x2802)
#define GL_TEXTURE_WRAP_T (0x2803)
#define GL_TEXTURE_ANISOTROPY (0x84FE)
#define GL_LINEAR (0x2601)
#define GL_LINEAR_MIPMAP_LINEAR (0x2703)
#define GL_REPEAT (0x2901)
#define GL_CLAMP_TO_EDGE (0x812F)
#define GL_ARRAY_BUFFER (0x8892)
#define GL_STREAM_DRAW (0x88E0)

static gboolean
resolve_gl (void)
{
	if (gl.ready)
		return TRUE;
	gl.gen_textures = (void (*) (gint, guint *)) rlGetProcAddress ("glGenTextures");
	gl.bind_texture = (void (*) (guint, guint)) rlGetProcAddress ("glBindTexture");
	gl.tex_image_2d = (void (*) (guint, gint, gint, gint, gint, gint, guint, guint, gconstpointer)) rlGetProcAddress ("glTexImage2D");
	gl.tex_image_3d = (void (*) (guint, gint, gint, gint, gint, gint, gint, guint, guint, gconstpointer)) rlGetProcAddress ("glTexImage3D");
	gl.tex_parameter = (void (*) (guint, guint, gint)) rlGetProcAddress ("glTexParameteri");
	gl.tex_parameter_f = (void (*) (guint, guint, gfloat)) rlGetProcAddress ("glTexParameterf");
	gl.generate_mipmap = (void (*) (guint)) rlGetProcAddress ("glGenerateMipmap");
	gl.copy_tex_3d = (void (*) (guint, gint, gint, gint, gint, gint, gint, gint, gint)) rlGetProcAddress ("glCopyTexSubImage3D");
	gl.buffer_data = (void (*) (guint, gssize, gconstpointer, guint)) rlGetProcAddress ("glBufferData");
	gl.get_uniform = (void (*) (guint, gint, gfloat *)) rlGetProcAddress ("glGetUniformfv");
	gl.ready = gl.get_uniform != NULL && gl.gen_textures != NULL && gl.bind_texture != NULL && gl.tex_image_2d != NULL && gl.tex_image_3d != NULL &&
	           gl.tex_parameter != NULL && gl.tex_parameter_f != NULL && gl.generate_mipmap != NULL && gl.copy_tex_3d != NULL &&
	           gl.buffer_data != NULL;
	return gl.ready;
}

/* a texture on unit 0, where rlgl expects anything */
static guint
new_texture (guint    target,
             gboolean repeat,
             gboolean mipmaps)
{
	guint id = 0;

	rlDrawRenderBatchActive ();
	rlActiveTextureSlot (0);
	gl.gen_textures (1, &id);
	gl.bind_texture (target, id);
	gl.tex_parameter (target, GL_TEXTURE_WRAP_S, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
	gl.tex_parameter (target, GL_TEXTURE_WRAP_T, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
	gl.tex_parameter (target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	gl.tex_parameter (target, GL_TEXTURE_MIN_FILTER, mipmaps ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
	return id;
}

static guint
new_map (guint         size,
         gint          internal,
         guint         format,
         guint         type,
         gconstpointer pixels,
         gboolean      repeat,
         gboolean      mipmaps)
{
	guint id = new_texture (GL_TEXTURE_2D, repeat, mipmaps);

	gl.tex_image_2d (GL_TEXTURE_2D, 0, internal, (gint) size, (gint) size, 0, format, type, pixels);
	if (mipmaps)
	{
		gl.generate_mipmap (GL_TEXTURE_2D);
		gl.tex_parameter_f (GL_TEXTURE_2D, GL_TEXTURE_ANISOTROPY, 4.0f);
	}
	gl.bind_texture (GL_TEXTURE_2D, 0);
	return id;
}

static guint
new_array (guint         width,
           guint         height,
           guint         layers,
           gconstpointer pixels,
           gboolean      repeat)
{
	guint id = new_texture (GL_TEXTURE_2D_ARRAY, repeat, TRUE);

	gl.tex_image_3d (GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, (gint) width, (gint) height, (gint) layers, 0, GL_RGBA, GL_UNSIGNED_BYTE,
	                 pixels);
	if (pixels != NULL)
	{
		gl.generate_mipmap (GL_TEXTURE_2D_ARRAY);
		gl.tex_parameter_f (GL_TEXTURE_2D_ARRAY, GL_TEXTURE_ANISOTROPY, 4.0f);
	}
	gl.bind_texture (GL_TEXTURE_2D_ARRAY, 0);
	return id;
}

/* ==========================================================================
 * Programs
 * ========================================================================== */

typedef enum
{
	U_MVP, U_VIEW, U_PASS, U_LIGHT, U_ORIGIN, U_EYE, U_TIME, U_GRID, U_LINES, U_SCALE, U_WET, U_GRASS,
	U_PATCH, U_RING, U_FORM, U_GRASS_WIND, U_GRASS_WAVE, U_GRASS_COLOR,
	U_PLANT_WIND, U_CUT, U_MORPH, U_BUMP, U_IMPOSTOR_FORM, U_FACE, U_THIN, U_SOFT,
	U_HEIGHTS, U_FINE, U_MAP, U_SPLAT, U_TINT, U_ROAD, U_COLORS, U_DETAILS,
	U_PLANT_COLORS, U_PLANT_NORMALS, U_IMPOSTOR_COLORS, U_IMPOSTOR_NORMALS,
	N_UNIFORMS
} Uniform;

/* the first of the samplers, and the unit each reads */
#define U_FIRST_SAMPLER (U_HEIGHTS)

static const struct
{
	const gchar *name;
	gint         unit;
} uniforms[N_UNIFORMS] = {
	{ "mvp", 0 }, { "landView", 0 }, { "landPass", 0 }, { "landLight", 0 }, { "landOrigin", 0 }, { "landEye", 0 }, { "landTime", 0 },
	{ "landGrid", 0 }, { "landLines", 0 }, { "landScale", 0 }, { "landWet", 0 }, { "landGrass", 0 },
	{ "grassPatch", 0 }, { "grassRing", 0 }, { "grassForm", 0 }, { "grassWind", 0 }, { "grassWave", 0 }, { "grassColor", 0 },
	{ "plantWind", 0 }, { "plantCut", 0 }, { "plantMorph", 0 }, { "plantBump", 0 }, { "impostorForm", 0 }, { "impostorFace", 0 }, { "lrgTranslucency", 0 }, { "shadowSoft", 0 },
	{ "landHeights", 1 }, { "landFine", 2 }, { "landMap", 4 }, { "landSplat", 5 }, { "landTint", 6 }, { "landRoad", 7 },
	{ "landColors", 8 }, { "landDetails", 9 },
	{ "plantColors", 1 }, { "plantNormals", 2 }, { "impostorColors", 8 }, { "impostorNormals", 9 }
};

typedef struct
{
	guint id;
	gint  loc[N_UNIFORMS];
} Program;

typedef enum
{
	KIND_GROUND,
	KIND_GRASS,
	KIND_PLANT,
	KIND_IMPOSTOR,
	KIND_AWAY,        /* the ground where no lamp and no decal reaches it */
	KIND_MIRROR,      /* what of the ground reflects, for ray traced reflections */
	N_KINDS
} Kind;

typedef struct
{
	LrgShaderAsset *lit_asset;
	Shader          depth_shader;
	Program         lit;
	Program         depth;
} Programs;

static void
find_uniforms (Program *program,
               guint    id)
{
	guint i;

	program->id = id;
	rlEnableShader (id);
	for (i = 0; i < N_UNIFORMS; i++)
	{
		program->loc[i] = rlGetLocationUniform (id, uniforms[i].name);
		if (i >= U_FIRST_SAMPLER && program->loc[i] >= 0)
			rlSetUniform (program->loc[i], &uniforms[i].unit, RL_SHADER_UNIFORM_INT, 1);
	}
	rlDisableShader ();
}

static gboolean
is_land (Kind kind)
{
	return kind == KIND_GROUND || kind == KIND_AWAY || kind == KIND_MIRROR;
}

/* The library of lit shaders without what the land never has: layers of
 * paint, light through solid ground, and the march through the air unless
 * there is one.  Switched off by a uniform, that code still cost the ground a
 * third of its time: it takes registers. */
static gchar *
lean_library (Kind     kind,
              gboolean air)
{
	GString *text = g_string_new (lrg_light_set_get_glsl_library ());

	g_string_replace (text, "uniform int lrgLayers;", "const int lrgLayers = 0;", 1);
	if (is_land (kind))
		g_string_replace (text, "uniform vec4 lrgTranslucency;", "const vec4 lrgTranslucency = vec4(0.0);", 1);
	if (!air)
		g_string_replace (text, "uniform vec4 airParams;", "const vec4 airParams = vec4(0.0);", 1);
	if (kind == KIND_AWAY)
	{
		g_string_replace (text, "uniform int useGrid;", "const int useGrid = 0;", 1);
		g_string_replace (text, "uniform int lightCount;", "const int lightCount = 0;", 1);
		g_string_replace (text, "uniform int lrgDecalOn;", "const int lrgDecalOn = 0;", 1);
	}
	return g_string_free_and_steal (text);
}

/* The unit of the cut in programs without lights; the others have a free one. */
#define CUT_UNIT (10)

/* @source without what ground of its own draws: pixels of the land, and blades that stand
 * there.  Takes @source; NULL stays NULL. */
static gchar *
with_cut (gchar    *source,
          gboolean  blades)
{
	static const gchar  place[] = "void land_place(", chosen[] = "    float yaw = r.z * 6.2831853;\n", start[] = "void main() {\n";
	g_autofree gchar   *before = NULL;
	GString            *text;

	if (source == NULL)
		return NULL;
	text = g_string_new_take (source);
	before = g_strconcat (lrg_ground_renderer_get_cut_glsl (), blades ? place : start,
	                      blades ? NULL : "    if (lrg_ground_cut(fragPosition)) discard;\n", NULL);
	if (g_string_replace (text, blades ? place : start, before, 1) != 1 ||
	    (blades && g_string_replace (text, chosen, "    if (lrg_ground_cut(vec3(c.x, 0.0, c.y) + landOrigin)) gone = true;\n    float yaw = r.z * 6.2831853;\n", 1) != 1))
		g_assert_not_reached ();
	return g_string_free_and_steal (text);
}

static gboolean
make_programs (Programs    *out,
               Kind         kind,
               gboolean     air,
               gboolean     cuts,
               const gchar *name,
               const gchar *place,
               const gchar *lit_fragment,
               const gchar *depth_vertex_source,
               const gchar *depth_fragment_source)
{
	g_autofree gchar  *fragment = g_strdup (lit_fragment);
	g_autofree gchar  *depth_vertex = g_strdup (depth_vertex_source);
	g_autofree gchar  *depth_fragment = g_strdup (depth_fragment_source);
	g_autofree gchar  *vertex = g_strconcat (place, LAND_LIT_MAIN_GLSL, NULL);
	g_autofree gchar  *library = lean_library (kind, air);
	g_autoptr(GError)  error = NULL;

	if (cuts && is_land (kind))
	{
		fragment = with_cut (g_steal_pointer (&fragment), FALSE);
		depth_fragment = with_cut (g_steal_pointer (&depth_fragment), FALSE);
	}
	else if (cuts && kind == KIND_GRASS)
	{
		vertex = with_cut (g_steal_pointer (&vertex), TRUE);
		depth_vertex = with_cut (g_steal_pointer (&depth_vertex), TRUE);
	}
	out->lit_asset = lrg_shader_asset_new ();
	lrg_shader_asset_set_name (out->lit_asset, name);
	lrg_shader_asset_set_lit (out->lit_asset, TRUE);
	lrg_shader_asset_set_library_source (out->lit_asset, library);
	lrg_shader_asset_set_source (out->lit_asset, LRG_SHADER_STAGE_VERTEX, vertex);
	lrg_shader_asset_set_source (out->lit_asset, LRG_SHADER_STAGE_FRAGMENT, fragment);
	if (!lrg_shader_asset_compile (out->lit_asset, &error))
	{
		g_warning ("LrgLandscapeComponent: %s: %s", name, error->message);
		return FALSE;
	}
	find_uniforms (&out->lit, lrg_shader_asset_get_shader_id (out->lit_asset));
	if (depth_vertex == NULL)
		return TRUE;
	out->depth_shader = lrg_glsl_load_shader (depth_vertex, depth_fragment);
	if (out->depth_shader.id == 0 || out->depth_shader.id == rlGetShaderIdDefault ())
	{
		g_warning ("LrgLandscapeComponent: the depth program of %s did not compile", name);
		return FALSE;
	}
	find_uniforms (&out->depth, out->depth_shader.id);
	return TRUE;
}

static void
set_float (const Program *p,
           Uniform        which,
           gfloat         value)
{
	if (p->loc[which] >= 0)
		rlSetUniform (p->loc[which], &value, RL_SHADER_UNIFORM_FLOAT, 1);
}

static void
set_vector (const Program *p,
            Uniform        which,
            const gfloat  *value,
            guint          components)
{
	if (p->loc[which] >= 0)
		rlSetUniform (p->loc[which], value, components == 3 ? RL_SHADER_UNIFORM_VEC3 : RL_SHADER_UNIFORM_VEC4, 1);
}

/* ==========================================================================
 * The object
 * ========================================================================== */

/* One individual in one detail on the graphics card. */
typedef struct
{
	guint  vao, vertices, indices;
	gint   n_bark, n_leaves;     /* indices */
} Shape;

typedef struct
{
	TreeModel *model;
	guint      color, normal;    /* textures */
	Shape      shape[TREE_MAX_VARIANTS][LRG_TREE_N_DETAILS];
	guint      layer;            /* the first impostor */
	guint      n_variants;       /* those that have one */
	gfloat     size;             /* the larger of height and width */
} Tree;

/* A plant of the document as it is chosen every frame. */
typedef struct
{
	guint         tree;          /* G_MAXUINT: nothing is drawn */
	gboolean      row;
	gboolean      shadows;
	LandInstance *instances;     /* as the land has them, with the layer of their impostor */
} Plant;

/* What one draw call draws of the buffer of instances. */
typedef struct
{
	guint first, n;
} Run;

typedef struct
{
	gfloat corner[2];
	gfloat size;
	gfloat coarse;
	gfloat morph[4];
} Node;

typedef struct
{
	gfloat corner[2];
	guint  ring;
} Patch;

struct _LrgLandscapeComponent
{
	LrgComponent   parent_instance;

	gchar         *path;
	gfloat         grass_density;
	gfloat         grass_distance;
	gfloat         detail_distance;
	gfloat         wind[3];          /* units a second */
	gfloat         wave[3];          /* what was asked for: the waves in the grass go with it */
	gfloat         flutter;
	gfloat         shake;            /* times flutter, by the wind of the moment */
	gboolean       cast_shadows;
	gfloat         cloud_cover;
	gfloat         cloud_shadow;
	gint           layer;
	gboolean       solid;

	/* what other things meet: the wide land, and its finer middle */
	LrgWorld3D        *world;        /* not owned */
	guint              bodies[2];
	gboolean           bodies_dirty;
	gfloat             bodies_at[3];
	gboolean           cut;          /* a rectangle belongs to ground that gives */
	gdouble            cut_low[2];
	gdouble            cut_high[2];
	LrgGroundRenderer *ground;       /* weak: what draws there */

	LrgLandscape  *document;
	LandData      *land;
	gboolean       tried;
	gfloat         time;

	/* shadows of clouds, for everything the renderer lights */
	LrgCloudLayer    *clouds;
	LrgGroundOverlay *overlay;
	LrgLightSet      *shaded;        /* what has the overlay */

	/* what the quality in use asked for in the last frame */
	gfloat         quality_density;
	gfloat         quality_distance;

	/* on the graphics card */
	gboolean       gpu_tried;
	gboolean       gpu;
	LandRays      *rays;             /* for ray traced reflections */
	Programs       programs[N_KINDS];
	gboolean       air;              /* whether they know volumetric air, */
	gboolean       cuts;             /* and to leave out what a ground draws itself */
	guint          heights, fine, map, splat, tint, road, colors, details;
	gfloat         scale[LAND_N_GROUNDS];
	gfloat         grass_color[3];
	guint          node_vao, node_vertices, node_indices;
	guint          node_n;
	gint           levels;           /* of squares; the largest covers the land */
	guint          tuft_vao[N_RINGS], tuft_vertices[N_RINGS], tuft_indices[N_RINGS];
	guint          tuft_n[N_RINGS];
	guint          quad_vao, quad_vertices, quad_indices;
	guint          stream;           /* the buffer of instances */
	Tree          *trees;
	guint          n_trees;
	Plant         *plants;           /* as in the land */
	guint          n_layers;
	gfloat         forms[MAX_LAYERS][4];
	gfloat         largest;          /* tree */
	gfloat         tallest;          /* plant, as it stands there */
	guint          impostor_colors, impostor_normals;

	/* what this frame draws */
	GArray        *instances;        /* LandInstance: plants, then impostors, then shadows */
	GArray        *nodes;            /* Node */
	GArray        *touched;          /* guint8 for each: a lamp or a decal reaches it */
	GArray        *patches;          /* Patch */
	GArray       **buckets;          /* LandInstance per tree, variant and detail, then their shadows */
	GArray        *far;              /* impostors */
	Run           *runs;             /* as the buckets */
	Run            far_run;
	guint          nodes_at;         /* bytes into the buffer */
	gboolean       dirty;
	gfloat         eye[3];
	gfloat         origin[3];
	guint          n_near, n_triangles;
};

G_DEFINE_FINAL_TYPE (LrgLandscapeComponent, lrg_landscape_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_LANDSCAPE_PATH,
	PROP_GRASS_DENSITY,
	PROP_GRASS_DISTANCE,
	PROP_DETAIL_DISTANCE,
	PROP_WIND,
	PROP_FLUTTER,
	PROP_CAST_SHADOWS,
	PROP_CLOUD_COVER,
	PROP_CLOUD_SHADOW,
	PROP_LAYER,
	PROP_SOLID,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

#define N_BUCKETS(self) ((self)->n_trees * TREE_MAX_VARIANTS * (LRG_TREE_N_DETAILS + 1))
#define BUCKET(tree, variant, detail) (((tree) * TREE_MAX_VARIANTS + (variant)) * (LRG_TREE_N_DETAILS + 1) + (detail))

static LandData *
get_land (LrgLandscapeComponent *self)
{
	g_autoptr(GError) error = NULL;

	if (self->land != NULL || self->tried || self->path == NULL)
		return self->land;
	self->tried = TRUE;
	self->land = _lrg_landscape_load (self->path, &self->document, &error);
	if (self->land == NULL)
		g_warning ("landscape3d: %s", error->message);
	return self->land;
}

LandData *
_lrg_landscape_component_get_land (LrgLandscapeComponent  *self,
                                   LrgLandscape          **out_document)
{
	LandData *land = get_land (self);

	*out_document = self->document;
	return land;
}

/* ==========================================================================
 * Onto the graphics card
 * ========================================================================== */

#define STRIDE (15)     /* floats of a vertex: position, uv, normal, colour, second uv, tangent */

static void
vertex_layout (guint stride)
{
	const gint bytes = (gint) stride * 4;

	rlSetVertexAttribute (0, 3, RL_FLOAT, FALSE, bytes, 0);
	rlEnableVertexAttribute (0);
	rlSetVertexAttribute (1, 2, RL_FLOAT, FALSE, bytes, 12);
	rlEnableVertexAttribute (1);
	rlSetVertexAttribute (2, 3, RL_FLOAT, FALSE, bytes, 20);
	rlEnableVertexAttribute (2);
	rlSetVertexAttribute (3, 4, RL_UNSIGNED_BYTE, TRUE, bytes, 32);
	rlEnableVertexAttribute (3);
	rlSetVertexAttribute (5, 2, RL_FLOAT, FALSE, bytes, 36);
	rlEnableVertexAttribute (5);
	rlSetVertexAttribute (4, 4, RL_FLOAT, FALSE, bytes, 44);
	rlEnableVertexAttribute (4);
}

/* Points the attributes of the instances into the stream. */
static void
instance_layout (LrgLandscapeComponent *self,
                 gsize                  offset)
{
	guint i;

	rlEnableVertexBuffer (self->stream);
	for (i = 0; i < 2; i++)
	{
		rlSetVertexAttribute (10 + i, 4, RL_FLOAT, FALSE, 32, (gint) offset + (gint) i * 16);
		rlEnableVertexAttribute (10 + i);
		rlSetVertexAttributeDivisor (10 + i, 1);
	}
}

static void
new_mesh (guint         *vao,
          guint         *vertices,
          guint         *indices,
          const gfloat  *data,
          guint          n_vertices,
          const guint16 *index,
          guint          n_indices)
{
	*vao = rlLoadVertexArray ();
	rlEnableVertexArray (*vao);
	*vertices = rlLoadVertexBuffer (data, (gint) (n_vertices * STRIDE * 4), FALSE);
	vertex_layout (STRIDE);
	*indices = rlLoadVertexBufferElement (index, (gint) (n_indices * 2), FALSE);
	rlDisableVertexArray ();
	rlDisableVertexBuffer ();
	rlDisableVertexBufferElement ();
}

static void
put_color (gfloat *to,
           gfloat  r,
           gfloat  g,
           gfloat  b,
           gfloat  a)
{
	const guint8 bytes[4] = { (guint8) (CLAMP (r, 0.0f, 1.0f) * 255.0f), (guint8) (CLAMP (g, 0.0f, 1.0f) * 255.0f),
	                          (guint8) (CLAMP (b, 0.0f, 1.0f) * 255.0f), (guint8) (CLAMP (a, 0.0f, 1.0f) * 255.0f) };

	memcpy (to, bytes, 4);
}

static void
upload_node (LrgLandscapeComponent *self)
{
	const guint         side = NODE_CELLS + 1;
	g_autofree gfloat  *data = g_new0 (gfloat, (gsize) side * side * STRIDE);
	g_autofree guint16 *index = g_new (guint16, (gsize) NODE_CELLS * NODE_CELLS * 6);
	guint               x, z, n = 0;

	for (z = 0; z < side; z++)
		for (x = 0; x < side; x++)
		{
			data[(z * side + x) * STRIDE] = (gfloat) x;
			data[(z * side + x) * STRIDE + 1] = (gfloat) z;
		}
	for (z = 0; z < NODE_CELLS; z++)
		for (x = 0; x < NODE_CELLS; x++)
		{
			const guint16 a = (guint16) (z * side + x), b = (guint16) (a + 1), c = (guint16) (a + side), d = (guint16) (c + 1);

			index[n++] = a, index[n++] = c, index[n++] = d;
			index[n++] = a, index[n++] = d, index[n++] = b;
		}
	self->node_n = n;
	new_mesh (&self->node_vao, &self->node_vertices, &self->node_indices, data, side * side, index, n);
}

/* A tuft: blades around its middle, each with its own way to lean. */
static void
upload_tuft (LrgLandscapeComponent *self,
             guint                  ring)
{
	static const guint  blades[N_RINGS] = { 15, 12, 8 };
	static const guint  steps[N_RINGS] = { 3, 2, 1 };
	static const gfloat wide[N_RINGS] = { 1.0f, 1.9f, 4.4f };
	g_autoptr(GArray)   data = g_array_new (FALSE, TRUE, sizeof (gfloat));
	g_autoptr(GArray)   index = g_array_new (FALSE, FALSE, sizeof (guint16));
	guint               b, i;

	for (b = 0; b < blades[ring]; b++)
	{
		const guint32 key = lrg_hash_mix (b * 0x9e3779b9U + ring * 77U + 5U);
		const gboolean flower = ring < 2 && b == 0;
		const gfloat  heading = ((gfloat) b + groom_rnd (key, 1)) / (gfloat) blades[ring] * 2.0f * (gfloat) G_PI;
		const gfloat  root[2] = { 0.5f * groom_rnd2 (key, 2), 0.5f * groom_rnd2 (key, 3) };
		const gfloat  lean = flower ? 0.15f : 0.2f + 1.0f * groom_rnd (key, 4);
		const gfloat  tall = flower ? 1.0f : 0.55f + 0.45f * groom_rnd (key, 5);
		const guint   n = flower ? 2 : steps[ring];
		const guint16 first = (guint16) (data->len / STRIDE);

		for (i = 0; i <= n; i++)
		{
			const gfloat t = (gfloat) i / (gfloat) n;
			gint         s;

			/* a flower is a stalk and, on it, a square petal */
			for (s = -1; s <= 1; s += 2)
			{
				gfloat v[STRIDE] = { 0.0f };

				v[0] = (gfloat) s * 0.5f * wide[ring] * (flower ? 0.6f : 1.0f - 0.92f * powf (t, 1.6f));
				v[1] = t * (flower ? 0.84f : 1.0f);
				v[2] = (gfloat) s * 0.45f;
				v[3] = root[0];
				v[4] = root[1];
				v[5] = cosf (heading);
				v[6] = sinf (heading);
				v[7] = lean;
				put_color (&v[8], groom_rnd (key, 6), tall, flower ? 1.0f : 0.0f, 1.0f);
				g_array_append_vals (data, v, STRIDE);
			}
			if (i > 0)
			{
				const guint16 a = (guint16) (first + (i - 1) * 2);
				const guint16 quad[6] = { a, (guint16) (a + 1), (guint16) (a + 3), a, (guint16) (a + 3), (guint16) (a + 2) };

				g_array_append_vals (index, quad, 6);
			}
		}
		if (flower)
		{
			const guint16 a = (guint16) (data->len / STRIDE);
			const guint16 quad[6] = { a, (guint16) (a + 1), (guint16) (a + 2), a, (guint16) (a + 2), (guint16) (a + 3) };

			for (i = 0; i < 4; i++)
			{
				gfloat v[STRIDE] = { 0.0f };

				v[0] = (i == 0 || i == 3 ? -1.0f : 1.0f) * (ring == 0 ? 0.75f : 1.0f);
				v[1] = i < 2 ? 0.95f : 1.0f;
				v[3] = root[0];
				v[4] = root[1];
				v[5] = cosf (heading);
				v[6] = sinf (heading);
				v[7] = lean;
				put_color (&v[8], groom_rnd (key, 6), tall, 1.0f, 1.0f);
				g_array_append_vals (data, v, STRIDE);
			}
			g_array_append_vals (index, quad, 6);
		}
	}
	self->tuft_n[ring] = index->len;
	new_mesh (&self->tuft_vao[ring], &self->tuft_vertices[ring], &self->tuft_indices[ring],
	          (const gfloat *) (gconstpointer) data->data, data->len / STRIDE, (const guint16 *) (gconstpointer) index->data, index->len);
}

static void
upload_quad (LrgLandscapeComponent *self)
{
	static const guint16 index[6] = { 0, 1, 2, 0, 2, 3 };
	gfloat               data[4 * STRIDE] = { 0.0f };
	guint                i;

	for (i = 0; i < 4; i++)
	{
		data[i * STRIDE] = i == 0 || i == 3 ? -1.0f : 1.0f;
		data[i * STRIDE + 1] = i < 2 ? 0.0f : 1.0f;
	}
	new_mesh (&self->quad_vao, &self->quad_vertices, &self->quad_indices, data, 4, index, 6);
}

static void
upload_shape (Shape             *shape,
              const LrgMeshData *mesh)
{
	const guint         n = MIN (lrg_mesh_data_get_n_vertices (mesh), 65535u);
	const gfloat       *p = lrg_mesh_data_get_positions (mesh, NULL), *normal = lrg_mesh_data_get_normals (mesh, NULL);
	const gfloat       *uv = lrg_mesh_data_get_uvs (mesh, NULL), *uv2 = lrg_mesh_data_get_uv2 (mesh, NULL);
	const gfloat       *color = lrg_mesh_data_get_colors (mesh, NULL), *root = lrg_mesh_data_get_tangents (mesh, NULL);
	gsize               n_indices = 0, first[2] = { 0, 0 }, count[2] = { 0, 0 };
	const guint32      *from = lrg_mesh_data_get_indices (mesh, &n_indices);
	g_autofree gfloat  *data = g_new (gfloat, (gsize) MAX (n, 1) * STRIDE);
	g_autofree guint16 *index = g_new (guint16, MAX (n_indices, 1));
	guint               i;
	gsize               k;

	for (i = 0; i < n; i++)
	{
		gfloat *v = data + (gsize) i * STRIDE;

		memcpy (v, p + (gsize) i * 3, 12);
		memcpy (v + 3, uv + (gsize) i * 2, 8);
		memcpy (v + 5, normal + (gsize) i * 3, 12);
		put_color (v + 8, color[i * 4], color[i * 4 + 1], color[i * 4 + 2], 1.0f);
		memcpy (v + 9, uv2 + (gsize) i * 2, 8);
		/* where the twig grows from, and its number */
		if (root != NULL)
			memcpy (v + 11, root + (gsize) i * 4, 16);
		else
			memset (v + 11, 0, 16);
	}
	for (k = 0; k < n_indices; k++)
		index[k] = (guint16) MIN (from[k], n - 1);
	lrg_mesh_data_get_submesh (mesh, 0, NULL, NULL, &first[0], &count[0]);
	lrg_mesh_data_get_submesh (mesh, 1, NULL, NULL, &first[1], &count[1]);
	shape->n_bark = (gint) count[0];
	shape->n_leaves = (gint) count[1];
	new_mesh (&shape->vao, &shape->vertices, &shape->indices, data, n, index, (guint) n_indices);
}

/* Eight pictures around each tree, then the normals of the same. */
static const gchar bake_vertex[] =
	LRG_GLSL_HEADER
	"in vec3 vertexPosition;\n"
	"in vec2 vertexTexCoord;\n"
	"in vec3 vertexNormal;\n"
	"in vec4 vertexColor;\n"
	"uniform vec4 bakeForm;\n"        /* half width, foot, height */
	"uniform vec2 bakeFrom;\n"        /* the way to the eye */
	"out vec2 fragTexCoord;\n"
	"out vec3 fragNormal;\n"
	"out vec4 fragColor;\n"
	"void main() {\n"
	"    vec2 right = vec2(bakeFrom.y, -bakeFrom.x);\n"
	"    float deep = dot(vertexPosition.xz, bakeFrom);\n"
	"    gl_Position = vec4(dot(vertexPosition.xz, right) / bakeForm.x,\n"
	"                       (vertexPosition.y - bakeForm.y) / bakeForm.z * 2.0 - 1.0, -deep / (bakeForm.x * 1.5), 1.0);\n"
	"    fragTexCoord = vertexTexCoord;\n"
	"    fragNormal = vertexNormal;\n"
	"    fragColor = vertexColor;\n"
	"}\n";

static const gchar bake_fragment[] =
	LRG_GLSL_HEADER
	"in vec2 fragTexCoord;\n"
	"in vec3 fragNormal;\n"
	"in vec4 fragColor;\n"
	"uniform sampler2D bakeColors;\n"
	"uniform int bakeNormals;\n"
	"out vec4 finalColor;\n"
	"void main() {\n"
	"    vec4 c = texture(bakeColors, fragTexCoord);\n"
	"    if (c.a < 0.26) discard;\n"
	"    vec3 color = pow(pow(c.rgb, vec3(2.2)) * fragColor.rgb, vec3(1.0 / 2.2));\n"
	"    finalColor = bakeNormals != 0 ? vec4(normalize(fragNormal) * 0.5 + 0.5, 1.0) : vec4(color, 1.0);\n"
	"}\n";

static void
bake_impostors (LrgLandscapeComponent *self)
{
	const gint    w = FRAME_SIZE * 4, h = FRAME_SIZE * 2;
	const gint    unit = 0;
	const gint    outer = (gint) rlGetActiveFramebuffer ();
	Shader        shader = lrg_glsl_load_shader (bake_vertex, bake_fragment);
	RenderTexture large = LoadRenderTexture (w * 2, h * 2), small = LoadRenderTexture (w, h);
	gint          form, from, normals, colors;
	guint         pass, i, v, f;

	self->impostor_colors = new_array ((guint) w, (guint) h, MAX (self->n_layers, 1), NULL, FALSE);
	self->impostor_normals = new_array ((guint) w, (guint) h, MAX (self->n_layers, 1), NULL, FALSE);
	form = rlGetLocationUniform (shader.id, "bakeForm");
	from = rlGetLocationUniform (shader.id, "bakeFrom");
	normals = rlGetLocationUniform (shader.id, "bakeNormals");
	colors = rlGetLocationUniform (shader.id, "bakeColors");
	SetTextureFilter (large.texture, TEXTURE_FILTER_BILINEAR);
	for (pass = 0; pass < 2; pass++)
	{
		const guint array = pass == 0 ? self->impostor_colors : self->impostor_normals;

		for (i = 0; i < self->n_trees; i++)
			for (v = 0; v < self->trees[i].n_variants; v++)
			{
				const Tree   *tree = &self->trees[i];
				/* what is far away need not be finer than it is seen */
				const Shape  *shape = &tree->shape[v][0];
				const guint   layer = tree->layer + v;
				const guint8 *mean = tree->model->color + ((gsize) tree->model->size / 8 * tree->model->size + tree->model->size / 2) * 4;
				gint          is_normals = (gint) pass;

				BeginTextureMode (large);
				/* what is empty has a leaf's colour, for the smaller copies */
				if (pass == 0)
					ClearBackground ((Color) { mean[0], mean[1], mean[2], 0 });
				else
					ClearBackground ((Color) { 128, 200, 128, 0 });
				rlDrawRenderBatchActive ();
				rlDisableColorBlend ();
				rlDisableBackfaceCulling ();
				rlEnableDepthTest ();
				rlEnableDepthMask ();
				rlEnableShader (shader.id);
				rlSetUniform (form, self->forms[layer], RL_SHADER_UNIFORM_VEC4, 1);
				rlSetUniform (normals, &is_normals, RL_SHADER_UNIFORM_INT, 1);
				rlSetUniform (colors, &unit, RL_SHADER_UNIFORM_INT, 1);
				rlActiveTextureSlot (0);
				rlEnableTexture (tree->color);
				rlEnableVertexArray (shape->vao);
				for (f = 0; f < 8; f++)
				{
					const gfloat angle = (gfloat) f / 8.0f * 2.0f * (gfloat) G_PI;
					const gfloat eye[2] = { cosf (angle), sinf (angle) };

					rlViewport ((gint) (f % 4) * FRAME_SIZE * 2, (gint) (f / 4) * FRAME_SIZE * 2, FRAME_SIZE * 2, FRAME_SIZE * 2);
					rlSetUniform (from, eye, RL_SHADER_UNIFORM_VEC2, 1);
					rlDrawVertexArrayElements (0, shape->n_bark + shape->n_leaves, NULL);
				}
				rlDisableVertexArray ();
				rlDisableShader ();
				rlDisableDepthTest ();
				EndTextureMode ();
				/* four samples a pixel */
				BeginTextureMode (small);
				rlDisableColorBlend ();
				DrawTexturePro (large.texture, (Rectangle) { 0, 0, (gfloat) (w * 2), (gfloat) (-h * 2) },
				                (Rectangle) { 0, 0, (gfloat) w, (gfloat) h }, (Vector2) { 0, 0 }, 0.0f, WHITE);
				rlDrawRenderBatchActive ();
				rlActiveTextureSlot (0);
				gl.bind_texture (GL_TEXTURE_2D_ARRAY, array);
				gl.copy_tex_3d (GL_TEXTURE_2D_ARRAY, 0, 0, 0, (gint) layer, 0, 0, w, h);
				gl.bind_texture (GL_TEXTURE_2D_ARRAY, 0);
				rlEnableColorBlend ();
				EndTextureMode ();
			}
		gl.bind_texture (GL_TEXTURE_2D_ARRAY, array);
		gl.generate_mipmap (GL_TEXTURE_2D_ARRAY);
		gl.bind_texture (GL_TEXTURE_2D_ARRAY, 0);
	}
	rlEnableBackfaceCulling ();
	UnloadRenderTexture (large);
	UnloadRenderTexture (small);
	UnloadShader (shader);
	rlEnableFramebuffer ((guint) outer);
}

/* The trees of the document, each file once. */
static void
load_trees (LrgLandscapeComponent *self)
{
	const guint n = self->land->n_plants;
	guint       i, k, v, d;

	self->trees = g_new0 (Tree, MAX (n, 1));
	self->plants = g_new0 (Plant, MAX (n, 1));
	for (i = 0; i < n; i++)
	{
		g_autoptr(GError)     error = NULL;
		g_autoptr(TreeModel)  model = _lrg_landscape_load_plant (self->document, i, &error);
		Tree                 *tree;

		self->plants[i].tree = G_MAXUINT;
		if (model == NULL)
		{
			g_warning ("landscape3d: plant %u: %s", i, error != NULL ? error->message : "not made");
			continue;
		}
		for (k = 0; k < self->n_trees; k++)
			if (strcmp (self->trees[k].model->name, model->name) == 0)
				break;
		if (k < self->n_trees)
		{
			self->plants[i].tree = k;
			continue;
		}
		/* each individual needs a layer of pictures of its own */
		if (self->n_layers + model->n_variants > MAX_LAYERS)
			g_warning ("landscape3d: plant %u: only %d individuals can be told apart, %u are drawn", i, MAX_LAYERS,
			           MAX_LAYERS - self->n_layers);
		if (self->n_layers == MAX_LAYERS)
			continue;
		self->plants[i].tree = k;
		tree = &self->trees[self->n_trees++];
		tree->n_variants = MIN (model->n_variants, MAX_LAYERS - self->n_layers);
		tree->model = (TreeModel *) g_steal_pointer (&model);
		tree->layer = self->n_layers;
		tree->color = new_map (tree->model->size, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, tree->model->color, TRUE, TRUE);
		tree->normal = new_map (tree->model->size, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, tree->model->normal, TRUE, TRUE);
		for (v = 0; v < tree->n_variants; v++)
		{
			const LrgMeshData *mesh = tree->model->mesh[v][0];
			const gfloat      *p = lrg_mesh_data_get_positions (mesh, NULL);
			gfloat             low[3], high[3], wide = 0.1f;
			guint              j;

			for (d = 0; d < LRG_TREE_N_DETAILS; d++)
				upload_shape (&tree->shape[v][d], tree->model->mesh[v][d]);
			if (!lrg_mesh_data_get_bounds (mesh, low, high))
				memset (low, 0, sizeof low), memset (high, 0, sizeof high);
			for (j = 0; j < lrg_mesh_data_get_n_vertices (mesh); j++)
				wide = MAX (wide, hypotf (p[j * 3], p[j * 3 + 2]));
			self->forms[self->n_layers][0] = wide;
			self->forms[self->n_layers][1] = low[1];
			self->forms[self->n_layers][2] = MAX (high[1] - low[1], 0.1f);
			self->n_layers++;
			tree->size = MAX (tree->size, MAX (high[1] - low[1], 2.0f * wide));
		}
		self->largest = MAX (self->largest, tree->size);
	}
	for (i = 0; i < n; i++)
	{
		g_autoptr(LrgLandscapePlant)  kind = (LrgLandscapePlant *) g_list_model_get_item (G_LIST_MODEL (self->document->plants), i);
		const LandPlant              *from = &self->land->plants[i];
		Plant                        *plant = &self->plants[i];
		const Tree                   *tree;

		if (plant->tree == G_MAXUINT)
			continue;
		tree = &self->trees[plant->tree];
		plant->row = kind->follow_slope;
		plant->shadows = kind->cast_shadows;
		plant->instances = (LandInstance *) g_memdup2 (from->instances, (gsize) MAX (from->n, 1) * sizeof (LandInstance));
		for (k = 0; k < from->n; k++)
		{
			LandInstance *one = &plant->instances[k];

			one->code = (gfloat) (tree->layer + (guint) one->code % tree->n_variants) +
			            (one->code - floorf (one->code));
			self->tallest = MAX (self->tallest, tree->size * one->scale);
		}
	}
	self->buckets = g_new0 (GArray *, MAX (N_BUCKETS (self), 1));
	self->runs = g_new0 (Run, MAX (N_BUCKETS (self), 1));
	for (i = 0; i < N_BUCKETS (self); i++)
		self->buckets[i] = g_array_new (FALSE, FALSE, sizeof (LandInstance));
}

static gboolean
make_kind (Programs *out,
           Kind      kind,
           gboolean  air,
           gboolean  cuts)
{
	switch (kind)
	{
	case KIND_GROUND:
		return make_programs (out, kind, air, cuts, "landscape-ground", LAND_GROUND_PLACE_GLSL, land_ground_fragment,
		                      LAND_DEPTH_VERTEX (LAND_GROUND_PLACE_GLSL),
		                      LAND_DEPTH_FRAGMENT ("uniform sampler2D landFine;\nuniform vec4 landGrid;\n"
		                      "uniform vec3 landOrigin;\nuniform sampler2D landMap;\n" LAND_NORMAL_GLSL,
		                      "    vec2 w = fragPosition.xz - landOrigin.xz;\n"
		                      "    vec3 fragNormal = land_normal(w, texture(landMap, ((w + landGrid.x) / landGrid.y + 0.5) / landGrid.z), 0.0);\n"));
	case KIND_GRASS:
		return make_programs (out, kind, air, cuts, "landscape-grass", LAND_GRASS_PLACE_GLSL, land_grass_fragment,
		                      LAND_DEPTH_VERTEX (LAND_GRASS_PLACE_GLSL),
		                      /* what grows hides the light like the ground does, not like walls */
		                      LAND_DEPTH_FRAGMENT ("", "    vec3 fragNormal = vec3(0.0, 1.0, 0.0);\n"));
	case KIND_PLANT:
		return make_programs (out, kind, air, cuts, "landscape-plant", LAND_PLANT_PLACE_GLSL, land_plant_fragment,
		                      LAND_DEPTH_VERTEX (LAND_PLANT_PLACE_GLSL),
		                      LAND_DEPTH_FRAGMENT (LAND_PLANT_ALPHA_GLSL "uniform sampler2D plantColors;\n",
		                      "    float leaf;\n    if (land_cut(plantColors, fragTexCoord, leaf)) discard;\n"));
	case KIND_IMPOSTOR:
		return make_programs (out, kind, air, cuts, "landscape-impostor", LAND_IMPOSTOR_PLACE_GLSL, land_impostor_fragment,
		                      LAND_DEPTH_VERTEX (LAND_IMPOSTOR_PLACE_GLSL),
		                      LAND_DEPTH_FRAGMENT (LAND_IMPOSTOR_ALPHA_GLSL,
		                      "    vec3 to = normalize(vec3(fragNormal.x, 0.0, fragNormal.z));\n"
		                      "    vec3 a, b;\n"
		                      "    float k = land_frames(fragTexCoord, to.xz, fragColor, a, b);\n"
		                      "    float lod = land_lod(fragTexCoord);\n"
		                      "    float alpha = mix(textureLod(impostorColors, a, lod).a, textureLod(impostorColors, b, lod).a, k);\n"
		                      "    if (land_gone(alpha, lod, fragColor.a, land_leaf(fragTexCoord * 256.0 + floor(fragColor.z) * 7.0, lod))) discard;\n"));
	case KIND_AWAY:
		return make_programs (out, kind, air, cuts, "landscape-away", LAND_GROUND_PLACE_GLSL, land_ground_fragment, NULL, NULL);
	case KIND_MIRROR:
	{
		GString  *text = g_string_new (LRG_RAY_MIRROR_GLSL);
		gboolean  made;

		/* the same ground up to where it would be lit; most of it is dry */
		g_string_append (text, land_ground_fragment);
		if (g_string_replace (text, LAND_GROUND_LIT, "    finalColor = lrg_ray_mirror(p, ng, w, s);\n", 1) != 1 ||
		    g_string_replace (text, LAND_GROUND_DRY, "    if (verge >= 0.9 && splat.b < 0.35 && bank >= 0.4) discard;\n", 1) != 1)
			g_assert_not_reached ();
		made = make_programs (out, kind, air, cuts, "landscape-mirror", LAND_GROUND_PLACE_GLSL, text->str, NULL, NULL);
		g_string_free (text, TRUE);
		return made;
	}
	default:
		return FALSE;
	}
}

static void
clear_programs (Programs *programs)
{
	g_clear_object (&programs->lit_asset);
	if (programs->depth_shader.id != 0 && programs->depth_shader.id != rlGetShaderIdDefault ())
		UnloadShader (programs->depth_shader);
	memset (programs, 0, sizeof *programs);
}

gboolean
_lrg_landscape_warm_programs (guint step)
{
	Programs programs;

	if (step >= N_KINDS || !IsWindowReady () || lrg_light_set_hook_unit_first () < LRG_LIGHT_SET_HOOK_UNIT)
		return FALSE;
	memset (&programs, 0, sizeof programs);
	(void) make_kind (&programs, (Kind) step, FALSE, FALSE);
	clear_programs (&programs);
	return TRUE;
}

static gboolean
ensure_gpu (LrgLandscapeComponent *self)
{
	LandData    *land = get_land (self);
	LandGrounds *grounds;
	gdouble         mean[3] = { 0.0, 0.0, 0.0 };
	gsize           i, n;
	guint           c;

	if (self->gpu_tried || land == NULL || !IsWindowReady ())
		return self->gpu;
	self->gpu_tried = TRUE;
	if (!resolve_gl () || lrg_light_set_hook_unit_first () < LRG_LIGHT_SET_HOOK_UNIT)
	{
		g_warning ("landscape3d: this driver has not enough texture units");
		return FALSE;
	}
	for (i = 0; i < N_KINDS; i++)
		if (!make_kind (&self->programs[i], (Kind) i, self->air, self->cuts))
			return FALSE;

	self->heights = new_map (land->n, GL_R32F, GL_RED, GL_FLOAT, land->heights, FALSE, FALSE);
	self->fine = new_map (LAND_NEAR_N, GL_R32F, GL_RED, GL_FLOAT, land->fine, FALSE, FALSE);
	self->map = new_map (land->n, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, land->map, FALSE, FALSE);
	self->splat = new_map (land->n, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, land->splat, FALSE, FALSE);
	self->tint = new_map (land->n, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, land->tint, FALSE, FALSE);
	self->road = new_map (land->n, GL_RG32F, GL_RG, GL_FLOAT, land->road, FALSE, FALSE);
	grounds = _lrg_landscape_load_grounds (self->document);
	self->colors = new_array (grounds->size, grounds->size, LAND_N_GROUNDS, grounds->color, TRUE);
	self->details = new_array (grounds->size, grounds->size, LAND_N_GROUNDS, grounds->detail, TRUE);
	memcpy (self->scale, grounds->scale, sizeof self->scale);
	n = (gsize) grounds->size * grounds->size;
	for (i = 0; i < n; i += 7)
		for (c = 0; c < 3; c++)
			mean[c] += pow (grounds->color[i * 4 + c] / 255.0, 2.2);
	for (c = 0; c < 3; c++)
		self->grass_color[c] = (gfloat) pow (mean[c] / (gdouble) ((n + 6) / 7), 1.0 / 2.2);
	self->rays = _lrg_land_rays_new (land, grounds);
	_lrg_land_grounds_free (grounds);

	/* the largest square reaches over the edge on all sides */
	for (self->levels = NODE_LEVELS; 0.5f * NODE_SMALLEST * (gfloat) (1 << (self->levels - 1)) < land->half; )
		self->levels++;
	upload_node (self);
	for (i = 0; i < N_RINGS; i++)
		upload_tuft (self, (guint) i);
	upload_quad (self);
	self->stream = rlLoadVertexBuffer (NULL, 1024, TRUE);
	rlDisableVertexBuffer ();
	load_trees (self);
	if (self->n_layers > 0)
		bake_impostors (self);
	self->gpu = TRUE;
	return TRUE;
}

static void
release_gpu (LrgLandscapeComponent *self)
{
	guint i, v, d;

	if (self->gpu_tried && IsWindowReady ())
	{
		const guint textures[] = { self->heights, self->fine, self->map, self->splat, self->tint, self->road, self->colors,
		                           self->details, self->impostor_colors, self->impostor_normals };
		const guint buffers[] = { self->node_vertices, self->node_indices, self->quad_vertices, self->quad_indices, self->stream };

		rlDrawRenderBatchActive ();
		for (i = 0; i < G_N_ELEMENTS (textures); i++)
			if (textures[i] != 0)
				rlUnloadTexture (textures[i]);
		for (i = 0; i < G_N_ELEMENTS (buffers); i++)
			if (buffers[i] != 0)
				rlUnloadVertexBuffer (buffers[i]);
		if (self->node_vao != 0)
			rlUnloadVertexArray (self->node_vao);
		if (self->quad_vao != 0)
			rlUnloadVertexArray (self->quad_vao);
		for (i = 0; i < N_RINGS; i++)
			if (self->tuft_vao[i] != 0)
			{
				rlUnloadVertexArray (self->tuft_vao[i]);
				rlUnloadVertexBuffer (self->tuft_vertices[i]);
				rlUnloadVertexBuffer (self->tuft_indices[i]);
			}
		for (i = 0; i < self->n_trees; i++)
		{
			rlUnloadTexture (self->trees[i].color);
			rlUnloadTexture (self->trees[i].normal);
			for (v = 0; v < self->trees[i].n_variants; v++)
				for (d = 0; d < LRG_TREE_N_DETAILS; d++)
				{
					rlUnloadVertexArray (self->trees[i].shape[v][d].vao);
					rlUnloadVertexBuffer (self->trees[i].shape[v][d].vertices);
					rlUnloadVertexBuffer (self->trees[i].shape[v][d].indices);
				}
		}
		for (i = 0; i < N_KINDS; i++)
			if (self->programs[i].depth_shader.id != 0)
				UnloadShader (self->programs[i].depth_shader);
	}
	g_clear_pointer (&self->rays, _lrg_land_rays_free);
	for (i = 0; i < N_KINDS; i++)
		g_clear_object (&self->programs[i].lit_asset);
	for (i = 0; self->buckets != NULL && i < N_BUCKETS (self); i++)
		g_array_unref (self->buckets[i]);
	g_clear_pointer (&self->buckets, g_free);
	g_clear_pointer (&self->runs, g_free);
	for (i = 0; i < self->n_trees; i++)
		_lrg_tree_model_unref (self->trees[i].model);
	g_clear_pointer (&self->trees, g_free);
	for (i = 0; self->plants != NULL && i < self->land->n_plants; i++)
		g_free (self->plants[i].instances);
	g_clear_pointer (&self->plants, g_free);
	memset (self->programs, 0, sizeof self->programs);
	self->n_trees = self->n_layers = 0;
	self->largest = self->tallest = 0.0f;
	self->heights = self->fine = self->map = self->splat = self->tint = self->road = self->colors = self->details = 0;
	self->impostor_colors = self->impostor_normals = 0;
	self->node_vao = self->node_vertices = self->node_indices = 0;
	self->quad_vao = self->quad_vertices = self->quad_indices = self->stream = 0;
	memset (self->tuft_vao, 0, sizeof self->tuft_vao);
	self->gpu = self->gpu_tried = FALSE;
}

/* ==========================================================================
 * Choosing
 * ========================================================================== */

typedef struct
{
	LrgLandscapeComponent *self;
	LrgRenderList         *list;
	LrgRenderItem          probe;      /* its box asks whether something is seen */
	gfloat                 eye[2];     /* on the land */
} Choice;

static gboolean
is_seen (Choice *c,
         gfloat  x0,
         gfloat  z0,
         gfloat  x1,
         gfloat  z1,
         gfloat  low,
         gfloat  high)
{
	const gfloat *o = c->self->origin;

	c->probe.bounds.min.x = x0 + o[0];
	c->probe.bounds.min.y = low + o[1];
	c->probe.bounds.min.z = z0 + o[2];
	c->probe.bounds.max.x = x1 + o[0];
	c->probe.bounds.max.y = high + o[1];
	c->probe.bounds.max.z = z1 + o[2];
	return _lrg_render_list_sees (c->list, &c->probe);
}

static gfloat
square_distance (const Choice *c,
                 gfloat        x,
                 gfloat        z,
                 gfloat        size)
{
	return hypotf (MAX (MAX (x - c->eye[0], c->eye[0] - x - size), 0.0f), MAX (MAX (z - c->eye[1], c->eye[1] - z - size), 0.0f));
}

static gfloat
range_of (const LrgLandscapeComponent *self,
          gint                         level)
{
	return level >= self->levels - 1 ? G_MAXFLOAT : NODE_SMALLEST * (gfloat) (1 << level) * NODE_RANGE;
}

static void
add_node (Choice *c,
          gfloat  x,
          gfloat  z,
          gfloat  size,
          gint    level,
          gfloat  coarse)
{
	const LandData *land = c->self->land;
	Node            node;

	if (!is_seen (c, x, z, x + size, z + size, land->low - 2.0f, land->high))
		return;
	node.corner[0] = x;
	node.corner[1] = z;
	node.size = size;
	node.coarse = coarse;
	node.morph[1] = level >= c->self->levels - 1 ? 1e9f : range_of (c->self, level);
	node.morph[0] = level >= c->self->levels - 1 ? 5e8f : 0.8f * node.morph[1];
	node.morph[2] = node.morph[3] = 0.0f;
	g_array_append_val (c->self->nodes, node);
}

/* FALSE when all of the square is too far away for its fineness. */
static gboolean
choose_nodes (Choice *c,
              gfloat  x,
              gfloat  z,
              gfloat  size,
              gint    level)
{
	const gfloat half = 0.5f * size;
	const gfloat away = square_distance (c, x, z, size);
	guint        i;

	if (away > range_of (c->self, level))
		return FALSE;
	if (level == 0 || away > range_of (c->self, level - 1))
	{
		add_node (c, x, z, size, level, 0.0f);
		return TRUE;
	}
	if (!is_seen (c, x, z, x + size, z + size, c->self->land->low - 2.0f, c->self->land->high))
		return TRUE;
	for (i = 0; i < 4; i++)
	{
		const gfloat cx = x + (i & 1) * half, cz = z + (gfloat) (i >> 1) * half;

		/* a quarter that is as coarse as this square */
		if (!choose_nodes (c, cx, cz, half, level - 1))
			add_node (c, cx, cz, half, level, 1.0f);
	}
	return TRUE;
}

/* tufts are this far apart in each ring; where it grows and shrinks */
static const gfloat ring_cell[N_RINGS] = { 0.15f, 0.30f, 0.75f };
static const gfloat ring_ends[N_RINGS + 1] = { 0.0f, 11.0f, 32.0f, 95.0f };

/* Whether no tuft of a patch stands, as the vertex stage would find out one by
 * one: all of it lies on a road, in a yard, on earth or on rock. */
static gboolean
is_bare (const LandData *land,
         gfloat          x,
         gfloat          z,
         gfloat          size)
{
	const gint   n = (gint) land->n;
	const gint   x0 = (gint) floorf ((x + land->half) / land->cell), x1 = (gint) ceilf ((x + size + land->half) / land->cell);
	const gint   z0 = (gint) floorf ((z + land->half) / land->cell), z1 = (gint) ceilf ((z + size + land->half) / land->cell);
	const gfloat road = MAX (0.5f * land->road_width, 0.01f) + 0.55f * land->shoulder - 0.35f;
	guint        still = 15;
	gint         ix, iz;

	for (iz = z0; still != 0 && iz <= z1; iz++)
		for (ix = x0; still != 0 && ix <= x1; ix++)
		{
			const gsize   at = (gsize) CLAMP (iz, 0, n - 1) * land->n + (gsize) CLAMP (ix, 0, n - 1);
			const guint8 *splat = land->splat + at * 4;

			/* what holds at every sample holds between them */
			still &= (fabsf (land->road[at * 2]) <= road ? 1u : 0u) | (splat[1] >= 192 ? 2u : 0u) |
			         (splat[2] >= 128 ? 4u : 0u) | (splat[3] >= 154 ? 8u : 0u);
		}
	return still != 0;
}

static void
choose_grass (Choice *c)
{
	LrgLandscapeComponent *self = c->self;
	const gfloat           density = self->grass_density * self->quality_density;
	const gfloat           far = self->grass_distance * self->quality_distance;
	guint                  ring;

	if (density <= 0.0f || far <= 0.0f || self->document->grass <= 0.0f)
		return;
	for (ring = 0; ring < N_RINGS; ring++)
	{
		const gfloat size = ring_cell[ring] * PATCH_TUFTS;
		const gfloat from = ring_ends[ring] * far * 0.85f, to = ring_ends[ring + 1] * far;
		const gint   x0 = (gint) floorf ((c->eye[0] - to) / size), x1 = (gint) floorf ((c->eye[0] + to) / size);
		const gint   z0 = (gint) floorf ((c->eye[1] - to) / size), z1 = (gint) floorf ((c->eye[1] + to) / size);
		gint         ix, iz;

		for (iz = z0; iz <= z1; iz++)
			for (ix = x0; ix <= x1; ix++)
			{
				const gfloat x = (gfloat) ix * size, z = (gfloat) iz * size;
				const gfloat nearest = square_distance (c, x, z, size);
				const gfloat furthest = hypotf (MAX (fabsf (c->eye[0] - x), fabsf (c->eye[0] - x - size)),
				                                MAX (fabsf (c->eye[1] - z), fabsf (c->eye[1] - z - size)));
				gfloat       h;
				Patch        patch;

				if (nearest > to || furthest < from || !_lrg_land_height (self->land, x + 0.5f * size, z + 0.5f * size, &h) ||
				    !is_seen (c, x - 0.5f, z - 0.5f, x + size + 0.5f, z + size + 0.5f, h - 0.4f * size - 0.5f, h + 0.4f * size + 1.0f) ||
				    is_bare (self->land, x, z, size))
					continue;
				patch.corner[0] = x;
				patch.corner[1] = z;
				patch.ring = ring;
				g_array_append_val (self->patches, patch);
			}
	}
}

/* Up to where each detail of a tree goes. */
static void
detail_ends (const LrgLandscapeComponent *self,
             const Tree                  *tree,
             gboolean                     row,
             gfloat                      *ends)
{
	const gfloat k = self->detail_distance * self->quality_distance;

	if (tree->size > 6.0f)
	{
		/* the picture is as good as a coarse mesh there */
		ends[0] = 2.0f * tree->size * k;
		ends[1] = 4.6f * tree->size * k;
		ends[2] = ends[1];
	}
	else
	{
		ends[0] = 3.4f * tree->size * k;
		ends[1] = 11.0f * tree->size * k;
		/* a row must not turn to the eye while that shows */
		ends[2] = (row ? 80.0f : 26.0f) * tree->size * k;
	}
}

/* The squares of plants within @reach of @x, @z: from out[0] up to out[1]
 * along X, from out[2] up to out[3] along Z. */
static void
squares_near (const LandData *land,
              gfloat          x,
              gfloat          z,
              gfloat          reach,
              guint          *out)
{
	const gfloat most = (gfloat) land->squares;

	out[0] = (guint) CLAMP (floorf ((x - reach + land->half) / LAND_SQUARE), 0.0f, most);
	out[1] = (guint) CLAMP (floorf ((x + reach + land->half) / LAND_SQUARE) + 1.0f, 0.0f, most);
	out[2] = (guint) CLAMP (floorf ((z - reach + land->half) / LAND_SQUARE), 0.0f, most);
	out[3] = (guint) CLAMP (floorf ((z + reach + land->half) / LAND_SQUARE) + 1.0f, 0.0f, most);
}

/* a plant this many of its sizes away is less than a pixel or two */
#define PLANT_REACH (700.0f)

static void
choose_plants (Choice *c)
{
	LrgLandscapeComponent *self = c->self;
	const LandData        *land = self->land;
	const gfloat           shadows = self->cast_shadows ? 85.0f : 0.0f;
	/* how far a plant reaches out of its square */
	const gfloat           wide = 0.5f * self->tallest + 1.0f;
	guint                  near_squares[4], across, q, s, k, i;

	squares_near (land, c->eye[0], c->eye[1], PLANT_REACH * self->largest, near_squares);
	across = near_squares[1] - near_squares[0];
	for (q = 0; q < across * (near_squares[3] - near_squares[2]); q++)
	{
		const guint    ix = near_squares[0] + q % across, iz = near_squares[2] + q / across;
		const gfloat   x = (gfloat) ix * LAND_SQUARE - land->half;
		const gfloat   z = (gfloat) iz * LAND_SQUARE - land->half;
		const gfloat   away = square_distance (c, x, z, LAND_SQUARE);
		const gboolean seen = is_seen (c, x - wide, z - wide, x + LAND_SQUARE + wide, z + LAND_SQUARE + wide, land->low - 2.0f,
		                               land->high + self->tallest);

		s = iz * land->squares + ix;
		if (!seen && away > shadows)
			continue;
		for (k = 0; k < land->n_plants; k++)
		{
			const Plant        *plant = &self->plants[k];
			const guint32      *first = land->plants[k].first;
			const guint         n = first[s + 1] - first[s];
			const LandInstance *from;
			const Tree         *tree;
			gfloat              ends[LRG_TREE_N_DETAILS];

			if (n == 0 || plant->tree == G_MAXUINT)
				continue;
			tree = &self->trees[plant->tree];
			if (away > PLANT_REACH * tree->size)
				continue;
			from = plant->instances + first[s];
			detail_ends (self, tree, plant->row, ends);
			if (away > ends[2] * (1.0f + FADE_BAND) && away > shadows + 2.0f * tree->size)
			{
				g_array_append_vals (self->far, from, n);
				continue;
			}
			for (i = 0; i < n; i++)
			{
				LandInstance one = from[i];
				const guint  variant = (guint) one.code - tree->layer;
				const gfloat d = hypotf (one.x - c->eye[0], one.z - c->eye[1]);
				const gfloat r = tree->size * one.scale;
				guint        detail;

				one.fade = 0.0f;
				if (d < shadows + r && plant->shadows)
					g_array_append_val (self->buckets[BUCKET (plant->tree, variant, LRG_TREE_N_DETAILS)], one);
				if (!seen || d > PLANT_REACH * r)
					continue;
				if (d >= ends[2])
				{
					/* it is complete before the mesh goes */
					one.fade = MIN ((d - ends[2]) / (ends[2] * FADE_BAND), 1.0f);
					g_array_append_val (self->far, one);
					if (one.fade >= 1.0f)
						continue;
				}
				if (!is_seen (c, one.x - r, one.z - r, one.x + r, one.z + r, one.y - 1.0f, one.y + r))
					continue;
				for (detail = 0; detail < LRG_TREE_N_DETAILS - 1; detail++)
					if (d < ends[detail] || (detail == 1 && ends[1] >= ends[2]))
						break;
				/* how far it is on its way to the next detail */
				one.fade = detail + 1 < LRG_TREE_N_DETAILS && ends[detail] < ends[2]
					? groom_smooth (0.55f * ends[detail], ends[detail], d) : 0.0f;
				g_array_append_val (self->buckets[BUCKET (plant->tree, variant, detail)], one);
				self->n_near++;
			}
		}
	}
}

/* rays meet plants up to here, times how large they are, and so many */
#define RAY_TREES  (110.0f)
#define RAY_BUSHES (60.0f)
#define RAY_PLANTS (640)

/* A plant that rays may meet. */
typedef struct
{
	gfloat away;
	guint  plant, i;
} RayPlant;

static gint
compare_ray_plants (gconstpointer a,
                    gconstpointer b)
{
	const RayPlant *p = (const RayPlant *) a, *q = (const RayPlant *) b;

	if (p->away != q->away)
		return p->away < q->away ? -1 : 1;
	return p->plant != q->plant ? (p->plant < q->plant ? -1 : 1) : (p->i > q->i) - (p->i < q->i);
}

void
_lrg_landscape_component_add_to_rays (LrgLandscapeComponent *self,
                                      LrgRayScene           *rays,
                                      const gfloat          *eye,
                                      gfloat                 distance)
{
	const LandData *land = self->land;
	const gfloat    at[2] = { eye[0] - self->origin[0], eye[2] - self->origin[2] };
	g_autoptr(GArray) found = NULL;
	guint           near_squares[4], across, q, s, k, i;

	if (!self->gpu)
		return;
	_lrg_land_rays_add_ground (self->rays, rays, self->origin, eye, distance);
	found = g_array_new (FALSE, FALSE, sizeof (RayPlant));
	squares_near (land, at[0], at[1], MIN (RAY_TREES, distance), near_squares);
	across = near_squares[1] - near_squares[0];
	for (q = 0; q < across * (near_squares[3] - near_squares[2]); q++)
	{
		s = (near_squares[2] + q / across) * land->squares + near_squares[0] + q % across;
		for (k = 0; k < land->n_plants; k++)
		{
			const guint32 *first = land->plants[k].first;
			const Tree    *tree;
			gfloat         most;

			if (self->plants[k].tree == G_MAXUINT)
				continue;
			tree = &self->trees[self->plants[k].tree];
			most = MIN (tree->size > 6.0f ? RAY_TREES : RAY_BUSHES, distance);
			for (i = first[s]; i < first[s + 1]; i++)
			{
				const LandInstance *one = &self->plants[k].instances[i];
				const RayPlant      candidate = { hypotf (one->x - at[0], one->z - at[1]), k, i };

				if (candidate.away <= most && (guint) one->code - tree->layer < tree->n_variants)
					g_array_append_val (found, candidate);
			}
		}
	}
	/* in a wood there are more than that: the nearest, all around */
	if (found->len > RAY_PLANTS)
	{
		g_array_sort (found, compare_ray_plants);
		g_array_set_size (found, RAY_PLANTS);
	}
	for (i = 0; i < found->len; i++)
	{
		const RayPlant     *from = &g_array_index (found, RayPlant, i);
		const LandInstance *one = &self->plants[from->plant].instances[from->i];
		const Tree         *tree = &self->trees[self->plants[from->plant].tree];

		_lrg_land_rays_add_plant (self->rays, rays, tree->model->mesh[(guint) one->code - tree->layer][LRG_TREE_N_DETAILS - 1],
		                          tree->color, one, self->origin);
	}
}

/* One buffer for everything: the nodes, then the instances of each bucket. */
static void
gather (LrgLandscapeComponent *self)
{
	guint i, v, d;

	/* a node is as large as an instance */
	G_STATIC_ASSERT (sizeof (Node) == sizeof (LandInstance));
	g_array_set_size (self->instances, 0);
	g_array_append_vals (self->instances, self->nodes->data, self->nodes->len);
	self->n_triangles = self->nodes->len * self->node_n / 3;
	for (i = 0; i < self->patches->len; i++)
		self->n_triangles += PATCH_TUFTS * PATCH_TUFTS * self->tuft_n[g_array_index (self->patches, Patch, i).ring] / 3;
	for (i = 0; i < N_BUCKETS (self); i++)
	{
		self->runs[i].first = self->instances->len;
		self->runs[i].n = self->buckets[i]->len;
		g_array_append_vals (self->instances, self->buckets[i]->data, self->buckets[i]->len);
	}
	self->far_run.first = self->instances->len;
	self->far_run.n = self->far->len;
	g_array_append_vals (self->instances, self->far->data, self->far->len);
	self->n_triangles += self->far->len * 2;
	for (i = 0; i < self->n_trees; i++)
		for (v = 0; v < TREE_MAX_VARIANTS; v++)
			for (d = 0; d < LRG_TREE_N_DETAILS; d++)
				self->n_triangles += self->runs[BUCKET (i, v, d)].n *
				                     (guint) (self->trees[i].shape[v][d].n_bark + self->trees[i].shape[v][d].n_leaves) / 3;
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

/* Programs that know more than the first ones did: a driver has less to do as long as there
 * is no volumetric air and no ground that draws itself. */
static void
make_again (LrgLandscapeComponent *self)
{
	guint i;

	for (i = 0; i < N_KINDS; i++)
	{
		Programs made;

		memset (&made, 0, sizeof made);
		if (make_kind (&made, (Kind) i, self->air, self->cuts))
		{
			clear_programs (&self->programs[i]);
			self->programs[i] = made;
		}
		else
			clear_programs (&made);
	}
}

static void
learn_air (LrgLandscapeComponent *self,
           LrgLightSet           *lights)
{
	if (self->air || lights == NULL || !lrg_light_set_get_air (lights, NULL, NULL, NULL))
		return;
	self->air = TRUE;
	make_again (self);
}

/* Tells @p what the ground draws itself, on @unit; without one, or without a unit for it, that
 * nothing is left out. */
static void
bind_cut (LrgLandscapeComponent *self,
          const Program         *p,
          Kind                   kind,
          gint                   unit)
{
	if (!self->cuts || !(is_land (kind) || kind == KIND_GRASS))
		return;
	if (lrg_light_set_hook_unit_usable (unit) || unit == CUT_UNIT)
		lrg_ground_renderer_bind_cut (self->ground, p->id, unit);
	else
		lrg_ground_renderer_bind_cut (NULL, p->id, uniforms[U_HEIGHTS].unit);
	rlEnableShader (p->id);
}

/* Which program the pass needs, bound and with what all of them share; NULL
 * when there is nothing to do. */
static const Program *
begin (LrgLandscapeComponent *self,
       LrgWorld3DRenderer    *renderer,
       Kind                   kind,
       gfloat                *face)
{
	const LrgWorld3DRenderPass pass = _lrg_world3d_renderer_get_item_pass (renderer);
	const LandData            *land = self->land;
	const Program             *p;
	Matrix                     view = rlGetMatrixModelview ();
	const gfloat               grid[4] = { land->half, land->cell, (gfloat) land->n, 0.5f * LAND_NEAR_CELL * (LAND_NEAR_N - 1) };
	const gfloat               lines[4] = { MAX (0.5f * land->road_width, 0.01f), land->shoulder, 0.5f * land->stream_width,
	                                        MAX (land->path_width, 0.01f) };
	gint                       mode = 0;

	/* pictures of this frame alone need it only once */
	if (self->dirty)
	{
		rlEnableVertexBuffer (self->stream);
		gl.buffer_data (GL_ARRAY_BUFFER, (gssize) MAX (self->instances->len, 1) * (gssize) sizeof (LandInstance),
		                self->instances->len > 0 ? self->instances->data : NULL, GL_STREAM_DRAW);
		rlDisableVertexBuffer ();
		self->dirty = FALSE;
	}
	memcpy (face, self->eye, 3 * sizeof (gfloat));
	face[3] = 0.0f;
	rlDrawRenderBatchActive ();
	if (self->ground != NULL && !self->cuts)
	{
		self->cuts = TRUE;
		make_again (self);
	}
	if (pass == LRG_WORLD3D_RENDER_PASS_SHADOW || pass == LRG_WORLD3D_RENDER_PASS_PREPASS)
	{
		gfloat light[4] = { 0.0f, 0.0f, 0.0f, 1.0f }, way[3] = { 0.0f, -1.0f, 0.0f };

		p = &self->programs[kind].depth;
		rlEnableShader (p->id);
		if (pass == LRG_WORLD3D_RENDER_PASS_SHADOW)
		{
			if (!lrg_shadow_renderer_get_pass_state (lrg_world3d_renderer_get_shadow_renderer (renderer), &mode, light, way))
				return NULL;
			mode = mode == 1 ? 2 : 1;
			if (mode == 1)
			{
				memcpy (face, way, sizeof way);
				face[3] = 1.0f;
			}
		}
		if (p->loc[U_PASS] >= 0)
			rlSetUniform (p->loc[U_PASS], &mode, RL_SHADER_UNIFORM_INT, 1);
		set_vector (p, U_LIGHT, light, 4);
		if (p->loc[U_VIEW] >= 0)
			rlSetUniformMatrix (p->loc[U_VIEW], view);
		bind_cut (self, p, kind, CUT_UNIT);
	}
	else
	{
		LrgRenderQuality *quality = lrg_world3d_renderer_get_active_quality (renderer);

		learn_air (self, lrg_world3d_renderer_get_light_set (renderer));
		if (quality != NULL)
			g_object_get (quality, "foliage-density", &self->quality_density, "foliage-distance", &self->quality_distance, NULL);
		else
			self->quality_density = self->quality_distance = 1.0f;
		p = &self->programs[kind].lit;
		lrg_shader_asset_bind_lights (self->programs[kind].lit_asset, lrg_world3d_renderer_get_light_set (renderer));
		lrg_material_reset_uniforms (p->id);
		rlEnableShader (p->id);
		bind_cut (self, p, kind, lrg_light_set_get_next_unit_private (lrg_world3d_renderer_get_light_set (renderer)));
		/* the soft shadows of leaves and blades are noise among noise: fewer
		 * samples do, and there are many layers of them */
		if (p->loc[U_SOFT] >= 0)
		{
			static const gfloat most[N_KINDS] = { 14.0f, 6.0f, 6.0f, 4.0f, 14.0f, 4.0f };
			gfloat              soft[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

			gl.get_uniform (p->id, p->loc[U_SOFT], soft);
			soft[2] = MIN (soft[2], most[kind]);
			set_vector (p, U_SOFT, soft, 4);
		}
	}
	if (p->loc[U_MVP] >= 0)
		rlSetUniformMatrix (p->loc[U_MVP], lrg_draw_cull_mul (rlGetMatrixProjection (), view));
	set_vector (p, U_ORIGIN, self->origin, 3);
	set_vector (p, U_EYE, self->eye, 3);
	set_vector (p, U_GRID, grid, 4);
	set_vector (p, U_LINES, lines, 4);
	set_float (p, U_TIME, self->time);
	return p;
}

static void
bind (gint     unit,
      guint    texture,
      gboolean array)
{
	rlActiveTextureSlot (unit);
	gl.bind_texture (array ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D, texture);
}

static void
bind_land (LrgLandscapeComponent *self)
{
	bind (uniforms[U_HEIGHTS].unit, self->heights, FALSE);
	bind (uniforms[U_FINE].unit, self->fine, FALSE);
	bind (uniforms[U_MAP].unit, self->map, FALSE);
	bind (uniforms[U_SPLAT].unit, self->splat, FALSE);
	bind (uniforms[U_TINT].unit, self->tint, FALSE);
	bind (uniforms[U_ROAD].unit, self->road, FALSE);
}

static void
end (void)
{
	gint unit;

	rlDisableVertexArray ();
	rlDisableVertexBuffer ();
	for (unit = 1; unit < 10; unit++)
	{
		rlActiveTextureSlot (unit);
		gl.bind_texture (GL_TEXTURE_2D, 0);
		gl.bind_texture (GL_TEXTURE_2D_ARRAY, 0);
	}
	rlActiveTextureSlot (0);
	rlDisableShader ();
}

static void
update_clouds (LrgLandscapeComponent *self,
               LrgWorld3DRenderer    *renderer);

/* The squares of the ground: all, or those whose entry of @touched is what
 * @kind is for. */
static void
draw_nodes (LrgLandscapeComponent *self,
            LrgWorld3DRenderer    *renderer,
            Kind                   kind,
            const guint8          *touched)
{
	const guint8   wanted = kind != KIND_AWAY;
	const Program *p;
	gfloat         face[4];
	guint          first, last;

	p = begin (self, renderer, kind, face);
	if (p == NULL)
		return;
	bind_land (self);
	bind (uniforms[U_COLORS].unit, self->colors, TRUE);
	bind (uniforms[U_DETAILS].unit, self->details, TRUE);
	if (p->loc[U_SCALE] >= 0)
		rlSetUniform (p->loc[U_SCALE], self->scale, RL_SHADER_UNIFORM_FLOAT, LAND_N_GROUNDS);
	set_float (p, U_WET, self->document->wetness);
	/* how far away there is grass */
	set_float (p, U_GRASS, self->grass_density * self->quality_density > 0.0f && self->document->grass > 0.0f
	           ? ring_ends[N_RINGS] * self->grass_distance * self->quality_distance : 0.0f);
	rlEnableVertexArray (self->node_vao);
	for (first = 0; first < self->nodes->len; first = last)
	{
		/* neighbours are mostly alike */
		for (last = first + 1; last < self->nodes->len && (touched == NULL || touched[last] == touched[first]); last++)
			;
		if (touched != NULL && touched[first] != wanted)
			continue;
		instance_layout (self, (gsize) first * sizeof (Node));
		rlDrawVertexArrayElementsInstanced (0, (gint) self->node_n, NULL, (gint) (last - first));
	}
	end ();
}

/* puddles further away than this mirror the sky alone */
#define MIRROR_REACH (160.0f)

/* Whether puddles or a brook may be in a square: there is a road, gravel or
 * water in it.  As LAND_GROUND_DRY has it, with room for what lies between two
 * samples. */
static gboolean
may_be_wet (const LrgLandscapeComponent *self,
            const Node                  *node)
{
	const LandData *land = self->land;
	const gint      n = (gint) land->n;
	const gfloat    dx = MAX (MAX (node->corner[0] - self->eye[0] + self->origin[0], self->eye[0] - self->origin[0] - node->corner[0] - node->size), 0.0f);
	const gfloat    dz = MAX (MAX (node->corner[1] - self->eye[2] + self->origin[2], self->eye[2] - self->origin[2] - node->corner[1] - node->size), 0.0f);
	const gint      x0 = (gint) floorf ((node->corner[0] + land->half) / land->cell);
	const gint      z0 = (gint) floorf ((node->corner[1] + land->half) / land->cell);
	const gint      cells = (gint) ceilf (node->size / land->cell) + 1;
	const gfloat    road = 0.5f * land->road_width + 0.9f + land->cell;
	const gfloat    brook = (0.5f * land->stream_width + 0.4f + land->cell) / 32.0f * 255.0f;
	gint            ix, iz;

	if (hypotf (dx, dz) > MIRROR_REACH)
		return FALSE;
	for (iz = z0; iz <= z0 + cells; iz++)
		for (ix = x0; ix <= x0 + cells; ix++)
		{
			const gsize at = (gsize) CLAMP (iz, 0, n - 1) * land->n + (gsize) CLAMP (ix, 0, n - 1);

			if ((land->road_width > 0.0f && fabsf (land->road[at * 2]) < road) || land->splat[at * 4 + 2] > 60 ||
			    (land->stream_width > 0.0f && fabsf ((gfloat) land->map[at * 4 + 2] - 127.5f) < brook))
				return TRUE;
		}
	return FALSE;
}

static void
draw_ground (const LrgRenderItem *item,
             LrgRenderCategory    category,
             gpointer             pass_data)
{
	LrgLandscapeComponent *self = LRG_LANDSCAPE_COMPONENT (item->user_data);
	LrgWorld3DRenderPass   pass;
	LrgLightSet           *lights;
	guint                  i, n;

	if (!self->gpu || !LRG_IS_WORLD3D_RENDERER (pass_data) || self->nodes->len == 0)
		return;
	pass = _lrg_world3d_renderer_get_item_pass (LRG_WORLD3D_RENDERER (pass_data));
	if (pass == LRG_WORLD3D_RENDER_PASS_SHADOW || pass == LRG_WORLD3D_RENDER_PASS_PREPASS)
	{
		draw_nodes (self, LRG_WORLD3D_RENDERER (pass_data), KIND_GROUND, NULL);
		return;
	}
	if (pass == LRG_WORLD3D_RENDER_PASS_RAYS)
	{
		g_array_set_size (self->touched, self->nodes->len);
		for (i = 0; i < self->nodes->len; i++)
			g_array_index (self->touched, guint8, i) = may_be_wet (self, &g_array_index (self->nodes, Node, i));
		draw_nodes (self, LRG_WORLD3D_RENDERER (pass_data), KIND_MIRROR, &g_array_index (self->touched, guint8, 0));
		return;
	}
	update_clouds (self, LRG_WORLD3D_RENDERER (pass_data));
	/* squares that a lamp or a decal touches, then the others */
	lights = lrg_world3d_renderer_get_light_set (LRG_WORLD3D_RENDERER (pass_data));
	g_array_set_size (self->touched, self->nodes->len);
	for (i = n = 0; i < self->nodes->len; i++)
	{
		const Node  *node = &g_array_index (self->nodes, Node, i);
		const gfloat x = node->corner[0] + self->origin[0], z = node->corner[1] + self->origin[2];
		/* where it is not yet its coarser parent it stays within itself */
		const gboolean touched = lights != NULL && lrg_light_set_touches_private (lights, x, z, x + node->size, z + node->size);

		g_array_index (self->touched, guint8, i) = touched;
		n += touched;
	}
	if (n > 0)
		draw_nodes (self, LRG_WORLD3D_RENDERER (pass_data), KIND_GROUND, &g_array_index (self->touched, guint8, 0));
	if (n < self->nodes->len)
		draw_nodes (self, LRG_WORLD3D_RENDERER (pass_data), KIND_AWAY, &g_array_index (self->touched, guint8, 0));
}

gboolean
_lrg_landscape_component_is_ground (const LrgRenderItem *item)
{
	return item->draw_func == draw_ground;
}

static void
draw_grass (const LrgRenderItem *item,
            LrgRenderCategory    category,
            gpointer             pass_data)
{
	static const gfloat    wide[N_RINGS] = { 0.0105f, 0.0115f, 0.0165f };
	LrgLandscapeComponent *self = LRG_LANDSCAPE_COMPONENT (item->user_data);
	const Program         *p;
	const gfloat           far = self->grass_distance * self->quality_distance;
	const gfloat           thin[4] = { 0.80f, 0.95f, 0.45f, 0.35f };
	const gfloat           lean[3] = { WIND_LEAN * self->wind[0], WIND_LEAN * self->wind[2], self->flutter * self->shake };
	const gfloat           wave[3] = { WIND_LEAN * self->wave[0], WIND_LEAN * self->wave[2], 0.0f };
	gfloat                 face[4];
	guint                  i, ring = G_MAXUINT;

	/* blades would only make the occlusion of the ground noisy, and they cost
	 * more vertices than pixels */
	if (!self->gpu || !LRG_IS_WORLD3D_RENDERER (pass_data) || self->patches->len == 0 ||
	    _lrg_world3d_renderer_get_item_pass (LRG_WORLD3D_RENDERER (pass_data)) == LRG_WORLD3D_RENDER_PASS_PREPASS ||
	    (p = begin (self, LRG_WORLD3D_RENDERER (pass_data), KIND_GRASS, face)) == NULL)
		return;
	bind_land (self);
	set_vector (p, U_GRASS_WIND, lean, 3);
	set_vector (p, U_GRASS_WAVE, wave, 3);
	set_vector (p, U_GRASS_COLOR, self->grass_color, 3);
	set_vector (p, U_THIN, thin, 4);
	rlDisableBackfaceCulling ();
	for (i = 0; i < self->patches->len; i++)
	{
		const Patch *patch = &g_array_index (self->patches, Patch, i);
		const gfloat place[4] = { patch->corner[0], patch->corner[1], ring_cell[patch->ring], PATCH_TUFTS };

		if (patch->ring != ring)
		{
			gfloat range[4], form[4];

			ring = patch->ring;
			range[0] = ring == 0 ? -2.0f : ring_ends[ring] * far * 0.85f;
			range[1] = ring == 0 ? -1.0f : ring_ends[ring] * far;
			range[2] = ring_ends[ring + 1] * far * (ring == N_RINGS - 1 ? 0.45f : 0.85f);
			range[3] = ring_ends[ring + 1] * far;
			form[0] = self->document->grass;
			form[1] = wide[ring];
			form[2] = self->grass_density * self->quality_density;
			form[3] = 0.0f;
			set_vector (p, U_RING, range, 4);
			set_vector (p, U_FORM, form, 4);
			rlEnableVertexArray (self->tuft_vao[ring]);
		}
		set_vector (p, U_PATCH, place, 4);
		rlDrawVertexArrayElementsInstanced (0, (gint) self->tuft_n[ring], NULL, PATCH_TUFTS * PATCH_TUFTS);
	}
	rlEnableBackfaceCulling ();
	end ();
}

/* params[0] is 1 for what only casts shadows. */
static void
draw_plants (const LrgRenderItem *item,
             LrgRenderCategory    category,
             gpointer             pass_data)
{
	LrgLandscapeComponent *self = LRG_LANDSCAPE_COMPONENT (item->user_data);
	const gboolean         shadow = item->params[0] > 0.5f;
	const gfloat           none[4] = { 1.0f, 1.0f, 1.0f, 0.0f };
	const gfloat           still[2] = { 0.0f, 0.0f };
	const gfloat           lean[3] = { WIND_LEAN * self->wind[0], WIND_LEAN * self->wind[2], self->flutter * self->shake };
	const Program         *p;
	gfloat                 face[4];
	guint                  i, v, d;

	if (!self->gpu || !LRG_IS_WORLD3D_RENDERER (pass_data) ||
	    (p = begin (self, LRG_WORLD3D_RENDERER (pass_data), KIND_PLANT, face)) == NULL)
		return;
	set_vector (p, U_PLANT_WIND, lean, 3);
	for (i = 0; i < self->n_trees; i++)
	{
		const Tree  *tree = &self->trees[i];
		const gfloat thin[4] = { tree->model->glow[0], tree->model->glow[1], tree->model->glow[2], tree->model->translucency };
		gboolean     bound = FALSE;

		for (v = 0; v < tree->n_variants; v++)
			for (d = shadow ? LRG_TREE_N_DETAILS : 0; d < (shadow ? LRG_TREE_N_DETAILS + 1 : LRG_TREE_N_DETAILS); d++)
			{
				const Run   *run = &self->runs[BUCKET (i, v, d)];
				const Shape *shape = &tree->shape[v][MIN (d, LRG_TREE_N_DETAILS - 1)];

				if (run->n == 0)
					continue;
				if (!bound)
				{
					bind (uniforms[U_PLANT_COLORS].unit, tree->color, FALSE);
					bind (uniforms[U_PLANT_NORMALS].unit, tree->normal, FALSE);
					bound = TRUE;
				}
				rlEnableVertexArray (shape->vao);
				instance_layout (self, (gsize) run->first * sizeof (LandInstance));
				if (shape->n_bark > 0)
				{
					set_float (p, U_CUT, 0.0f);
					set_float (p, U_BUMP, 1.1f);
					set_vector (p, U_THIN, none, 4);
					/* wood stays as it is */
					if (p->loc[U_MORPH] >= 0)
						rlSetUniform (p->loc[U_MORPH], still, RL_SHADER_UNIFORM_VEC2, 1);
					rlDrawVertexArrayElementsInstanced (0, shape->n_bark, NULL, (gint) run->n);
				}
				if (shape->n_leaves > 0)
				{
					const gfloat *step = tree->model->keep;
					const gfloat  morph[2] = { d < 2 ? step[d + 1] : 0.0f,
					                           d < 2 ? tree->model->larger[d + 1] / tree->model->larger[d] : 0.0f };

					if (p->loc[U_MORPH] >= 0)
						rlSetUniform (p->loc[U_MORPH], morph, RL_SHADER_UNIFORM_VEC2, 1);
					set_float (p, U_CUT, 0.45f);
					set_float (p, U_BUMP, 0.8f);
					set_vector (p, U_THIN, thin, 4);
					rlDisableBackfaceCulling ();
					rlDrawVertexArrayElementsInstanced (shape->n_bark, shape->n_leaves, NULL, (gint) run->n);
					if (!shadow)
						rlEnableBackfaceCulling ();
				}
			}
	}
	end ();
}

static void
draw_impostors (const LrgRenderItem *item,
                LrgRenderCategory    category,
                gpointer             pass_data)
{
	LrgLandscapeComponent *self = LRG_LANDSCAPE_COMPONENT (item->user_data);
	const gfloat           thin[4] = { 0.92f, 1.0f, 0.55f, 0.25f };
	const Program         *p;
	gfloat                 face[4];

	if (!self->gpu || !LRG_IS_WORLD3D_RENDERER (pass_data) || self->far_run.n == 0 ||
	    (p = begin (self, LRG_WORLD3D_RENDERER (pass_data), KIND_IMPOSTOR, face)) == NULL)
		return;
	bind (uniforms[U_IMPOSTOR_COLORS].unit, self->impostor_colors, TRUE);
	bind (uniforms[U_IMPOSTOR_NORMALS].unit, self->impostor_normals, TRUE);
	if (p->loc[U_IMPOSTOR_FORM] >= 0)
		rlSetUniform (p->loc[U_IMPOSTOR_FORM], self->forms, RL_SHADER_UNIFORM_VEC4, MAX_LAYERS);
	set_vector (p, U_FACE, face, 4);
	set_vector (p, U_THIN, thin, 4);
	rlDisableBackfaceCulling ();
	rlEnableVertexArray (self->quad_vao);
	instance_layout (self, (gsize) self->far_run.first * sizeof (LandInstance));
	rlDrawVertexArrayElementsInstanced (0, 6, NULL, (gint) self->far_run.n);
	rlEnableBackfaceCulling ();
	end ();
}

/* ==========================================================================
 * The component
 * ========================================================================== */

static void
lrg_landscape_component_collect_render (LrgComponent  *component,
                                        LrgRenderList *list)
{
	static const struct
	{
		void  (*draw) (const LrgRenderItem *item, LrgRenderCategory category, gpointer pass_data);
		guint   flags;
		gfloat  shadow;
	} parts[] = {
		{ draw_ground, 0, 0.0f },
		{ draw_grass, LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED, 0.0f },
		{ draw_plants, LRG_RENDER_ITEM_FLAG_CUTOUT, 0.0f },
		{ draw_impostors, LRG_RENDER_ITEM_FLAG_CUTOUT | LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED, 0.0f },
		{ draw_plants, LRG_RENDER_ITEM_FLAG_CUTOUT | LRG_RENDER_ITEM_FLAG_CAST_SHADOW | LRG_RENDER_ITEM_FLAG_SHADOW_ONLY, 1.0f }
	};
	LrgLandscapeComponent *self = LRG_LANDSCAPE_COMPONENT (component);
	LrgEntity3D           *entity = lrg_component_get_entity (component);
	gfloat                 root;
	LrgRenderItem          base;
	LrgBoundingBox3D       local;
	Choice                 c;
	guint                  i;

	if (entity == NULL || get_land (self) == NULL || !ensure_gpu (self))
		return;
	root = NODE_SMALLEST * (gfloat) (1 << (self->levels - 1));
	lrg_render_item_init_for_entity (&base, entity, component);
	if (self->layer >= 0)
		base.layer = (guint) self->layer;
	memcpy (self->origin, base.world_matrix + 12, sizeof self->origin);
	lrg_render_list_get_eye (list, self->eye);

	memset (&c, 0, sizeof c);
	c.self = self;
	c.list = list;
	c.probe = base;
	c.probe.flags = LRG_RENDER_ITEM_FLAG_NONE;
	c.eye[0] = self->eye[0] - self->origin[0];
	c.eye[1] = self->eye[2] - self->origin[2];
	self->n_near = 0;
	g_array_set_size (self->nodes, 0);
	g_array_set_size (self->patches, 0);
	g_array_set_size (self->far, 0);
	for (i = 0; i < N_BUCKETS (self); i++)
		g_array_set_size (self->buckets[i], 0);
	(void) choose_nodes (&c, -0.5f * root, -0.5f * root, root, self->levels - 1);
	choose_grass (&c);
	choose_plants (&c);
	gather (self);
	self->dirty = TRUE;

	local.min.x = local.min.z = -0.5f * root;
	local.max.x = local.max.z = 0.5f * root;
	local.min.y = self->land->low - 5.0f;
	local.max.y = self->land->high + MAX (self->tallest, 5.0f);
	base.bounds.min.x = local.min.x + self->origin[0];
	base.bounds.min.y = local.min.y + self->origin[1];
	base.bounds.min.z = local.min.z + self->origin[2];
	base.bounds.max.x = local.max.x + self->origin[0];
	base.bounds.max.y = local.max.y + self->origin[1];
	base.bounds.max.z = local.max.z + self->origin[2];
	base.kind = LRG_RENDER_ITEM_CUSTOM;
	base.user_data = self;
	for (i = 0; i < G_N_ELEMENTS (parts); i++)
	{
		LrgRenderItem item = base;

		if (parts[i].shadow > 0.0f && !self->cast_shadows)
			continue;
		item.draw_func = parts[i].draw;
		item.flags = (LrgRenderItemFlags) (parts[i].flags | LRG_RENDER_ITEM_FLAG_RECEIVE_SHADOW | LRG_RENDER_ITEM_FLAG_NO_CULL);
		item.params[0] = parts[i].shadow;
		item.sort_key = ((guint64) LRG_RENDER_ITEM_CUSTOM << 56) | (guint64) (0x300u + i);
		lrg_render_list_add (list, &item);
	}
}

static void
lrg_landscape_component_update (LrgComponent *component,
                                gfloat        delta)
{
	LrgLandscapeComponent *self = LRG_LANDSCAPE_COMPONENT (component);

	if (!isfinite (delta) || delta <= 0.0f)
		return;
	self->time = fmodf (self->time + delta, TIME_PERIOD);
	if (self->clouds != NULL)
	{
		lrg_cloud_layer_set_wind (self->clouds, (gdouble) (self->wind[0] * CLOUD_SPEED), (gdouble) (self->wind[2] * CLOUD_SPEED));
		lrg_cloud_layer_advance (self->clouds, (gdouble) delta);
	}
}

static void
lrg_landscape_component_attached (LrgComponent *component,
                                  LrgEntity3D  *entity)
{
	LrgLandscapeComponent *self = LRG_LANDSCAPE_COMPONENT (component);

	/* while the level loads, where the asset cache has it at hand */
	if (get_land (self) != NULL && IsWindowReady ())
		(void) ensure_gpu (self);
}

static void
shade (LrgLandscapeComponent *self,
       LrgLightSet           *lights);

static void
drop_land (LrgLandscapeComponent *self)
{
	/* the clouds are those of the document's seed */
	shade (self, NULL);
	g_clear_object (&self->overlay);
	g_clear_object (&self->clouds);
	release_gpu (self);
	g_clear_object (&self->document);
	g_clear_pointer (&self->land, _lrg_land_data_unref);
	self->tried = FALSE;
	self->bodies_dirty = TRUE;
}

/* Hands the shadows of the clouds to @lights, or takes them back. */
static void
shade (LrgLandscapeComponent *self,
       LrgLightSet           *lights)
{
	if (lights == self->shaded)
		return;
	if (self->shaded != NULL)
	{
		if (lrg_light_set_get_ground_overlay (self->shaded) == self->overlay)
			lrg_light_set_set_ground_overlay (self->shaded, NULL);
		g_clear_weak_pointer (&self->shaded);
	}
	/* one that has its own weather keeps it */
	if (lights != NULL && lrg_light_set_get_ground_overlay (lights) == NULL)
	{
		lrg_light_set_set_ground_overlay (lights, self->overlay);
		g_set_weak_pointer (&self->shaded, lights);
	}
}

static void
drop_bodies (LrgLandscapeComponent *self,
             LrgDynamicsWorld      *physics);

/* What does not draw any more gives no shadow either. */
static void
lrg_landscape_component_detached (LrgComponent *component,
                                  LrgEntity3D  *entity)
{
	shade (LRG_LANDSCAPE_COMPONENT (component), NULL);
}

static void
lrg_landscape_component_world_exited (LrgComponent *component,
                                      LrgWorld3D   *world)
{
	LrgLandscapeComponent *self = LRG_LANDSCAPE_COMPONENT (component);

	shade (self, NULL);
	drop_bodies (self, lrg_world3d_get_physics (world));
	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	self->world = NULL;
}

static void
enabled_changed (LrgLandscapeComponent *self)
{
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
		shade (self, NULL);
}

static void
update_clouds (LrgLandscapeComponent *self,
               LrgWorld3DRenderer    *renderer)
{
	gfloat way[3];

	if (self->cloud_cover <= 0.0f || self->cloud_shadow <= 0.0f)
	{
		shade (self, NULL);
		return;
	}
	if (self->clouds == NULL)
	{
		self->clouds = lrg_cloud_layer_new (self->document->seed);
		self->overlay = lrg_ground_overlay_new ();
		lrg_cloud_layer_set_altitude (self->clouds, 900.0f, 1300.0f);
		lrg_cloud_layer_set_scale (self->clouds, 420.0f);
		lrg_cloud_layer_set_offset (self->clouds, 0.0, 0.0);
		lrg_ground_overlay_set_cloud_layer (self->overlay, self->clouds);
	}
	lrg_cloud_layer_set_coverage (self->clouds, self->cloud_cover);
	lrg_cloud_layer_set_shadow_strength (self->clouds, self->cloud_shadow);
	lrg_world3d_renderer_get_sun_direction (renderer, way);
	way[0] = -way[0];
	way[1] = -way[1];
	way[2] = -way[2];
	lrg_ground_overlay_set_sun_direction (self->overlay, way);
	shade (self, lrg_world3d_renderer_get_light_set (renderer));
}

/* ==========================================================================
 * What other things meet
 * ========================================================================== */

/* Half the side of the finer middle */
#define FINE_HALF (0.5 * LAND_NEAR_CELL * (LAND_NEAR_N - 1))

static void
drop_bodies (LrgLandscapeComponent *self,
             LrgDynamicsWorld      *physics)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (self->bodies); i++)
	{
		if (self->bodies[i] != LRG_PHYSICS_NO_BODY && physics != NULL && self->world != NULL)
			_lrg_physics_body_destroy (self->world, physics, self->bodies[i]);
		self->bodies[i] = LRG_PHYSICS_NO_BODY;
	}
}

/* Takes the cells out of @heights that lie in the rectangle from @low to @high whole.  A cell is
 * gone when one of its corners is: so only corners that have such cells on all sides go.  A
 * rectangle that is one cell wide has none and stays under what lies there. */
static void
take_out (gfloat        *heights,
          guint          n,
          gdouble        half,
          gdouble        cell,
          const gdouble *low,
          const gdouble *high)
{
	gint first[2], last[2];
	gint x, z;
	guint i;

	for (i = 0; i < 2u; i++)
	{
		first[i] = (gint) ceil (CLAMP ((low[i] + half) / cell, -1.0, (gdouble) n) - 1e-6) + 1;
		last[i] = (gint) floor (CLAMP ((high[i] + half) / cell, -1.0, (gdouble) n) + 1e-6) - 1;
	}
	for (z = MAX (first[1], 0); z <= MIN (last[1], (gint) n - 1); z++)
		for (x = MAX (first[0], 0); x <= MIN (last[0], (gint) n - 1); x++)
			heights[(gsize) z * n + (gsize) x] = LRG_PHYSICS_HEIGHTFIELD_HOLE;
}

static void
build_bodies (LrgLandscapeComponent *self,
              LrgEntity3D           *entity,
              LrgDynamicsWorld      *physics)
{
	const LandData    *land = self->land;
	const gfloat       turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	LrgPhysicsBodyDesc desc;
	guint              i;

	_lrg_physics_body_desc_init (&desc);
	desc.kind = LRG_DYNAMICS_BODY_STATIC;
	for (i = 0; i < 2u; i++)
	{
		const guint                n = i == 0 ? land->n : LAND_NEAR_N;
		const gdouble              half = i == 0 ? (gdouble) land->half : FINE_HALF;
		const gdouble              cell = i == 0 ? (gdouble) land->cell : LAND_NEAR_CELL;
		const gfloat               place[3] = { (gfloat) (self->bodies_at[0] - half), self->bodies_at[1], (gfloat) (self->bodies_at[2] - half) };
		g_autofree gfloat         *heights = NULL;
		g_autoptr(LrgPhysicsShape) shape = NULL;
		g_autoptr(GError)          error = NULL;
		guint                      x, z;

		/* land that is smaller than its middle */
		if (i == 1 && (land->fine == NULL || !(land->half > (gfloat) FINE_HALF)))
			break;
		heights = g_new (gfloat, (gsize) n * n);
		if (i == 0)
		{
			memcpy (heights, land->heights, (gsize) n * n * sizeof (gfloat));
			if (land->fine != NULL && land->half > (gfloat) FINE_HALF)
			{
				const gdouble low[2] = { -FINE_HALF, -FINE_HALF }, high[2] = { FINE_HALF, FINE_HALF };

				take_out (heights, n, half, cell, low, high);
			}
		}
		else
			for (z = 0; z < n; z++)
				for (x = 0; x < n; x++)
					(void) _lrg_land_height (land, (gfloat) (x * cell - half), (gfloat) (z * cell - half), &heights[(gsize) z * n + x]);
		if (self->cut)
		{
			const gdouble low[2] = { self->cut_low[0] - self->bodies_at[0], self->cut_low[1] - self->bodies_at[2] };
			const gdouble high[2] = { self->cut_high[0] - self->bodies_at[0], self->cut_high[1] - self->bodies_at[2] };

			take_out (heights, n, half, cell, low, high);
		}
		shape = lrg_physics_shape_new_heightfield (heights, n * n, n, n, (gfloat) cell, 1.0f, (gfloat) cell, &error);
		if (shape == NULL)
		{
			g_warning ("landscape3d: it is not solid: %s", error->message);
			break;
		}
		self->bodies[i] = _lrg_physics_body_create (self->world, physics, entity, shape, &desc);
		if (self->bodies[i] != LRG_PHYSICS_NO_BODY)
			(void) lrg_dynamics_world_set_pose (physics, self->bodies[i], place, turn, NULL);
	}
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *old_physics,
                        LrgDynamicsWorld *new_physics)
{
	drop_bodies (LRG_LANDSCAPE_COMPONENT (client), old_physics);
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgLandscapeComponent *self = LRG_LANDSCAPE_COMPONENT (client);
	LrgEntity3D           *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gfloat                 m[16];

	if (!self->solid && self->bodies[0] == LRG_PHYSICS_NO_BODY)
		return;
	if (!self->solid || entity == NULL || !lrg_component_get_enabled (LRG_COMPONENT (self)) ||
	    !lrg_entity3d_is_active_in_hierarchy (entity) || get_land (self) == NULL)
	{
		drop_bodies (self, physics);
		return;
	}
	lrg_entity3d_get_world_matrix (entity, m);
	if (self->bodies[0] != LRG_PHYSICS_NO_BODY && !self->bodies_dirty && memcmp (m + 12, self->bodies_at, sizeof self->bodies_at) == 0)
		return;
	drop_bodies (self, physics);
	self->bodies_dirty = FALSE;
	memcpy (self->bodies_at, m + 12, sizeof self->bodies_at);
	build_bodies (self, entity, physics);
}

static const LrgPhysicsClientClass landscape_client = {
	client_physics_changed,
	client_pre_step,
	NULL,
	NULL
};

static void
lrg_landscape_component_world_entered (LrgComponent *component,
                                       LrgWorld3D   *world)
{
	LrgLandscapeComponent *self = LRG_LANDSCAPE_COMPONENT (component);

	self->world = world;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_COLLIDER, &landscape_client);
}

gboolean
_lrg_landscape_component_set_cut (LrgLandscapeComponent *self,
                                  gdouble               *low,
                                  gdouble               *high)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gfloat       m[16];
	gdouble      half, cell;
	guint        i;

	if (low == NULL || high == NULL)
	{
		self->bodies_dirty = self->bodies_dirty || self->cut;
		self->cut = FALSE;
		return TRUE;
	}
	if (entity == NULL || get_land (self) == NULL)
		return FALSE;
	lrg_entity3d_get_world_matrix (entity, m);
	/* whole cells: of the finer middle where it is all in that, but for its last cell */
	half = self->land->half;
	cell = self->land->cell;
	if (self->land->fine != NULL && half > FINE_HALF)
	{
		gboolean within = TRUE;

		for (i = 0; i < 2u; i++)
			within = within && low[i] - m[12u + 2u * i] >= LAND_NEAR_CELL - FINE_HALF && high[i] - m[12u + 2u * i] <= FINE_HALF - LAND_NEAR_CELL;
		if (within)
		{
			half = FINE_HALF;
			cell = LAND_NEAR_CELL;
		}
	}
	for (i = 0; i < 2u; i++)
	{
		const gdouble from = m[12u + 2u * i] - half;

		self->cut_low[i] = from + cell * floor ((low[i] - from) / cell + 1e-6);
		self->cut_high[i] = from + cell * ceil ((high[i] - from) / cell - 1e-6);
		if (self->cut_low[i] < m[12u + 2u * i] - (gdouble) self->land->half - 1e-3 ||
		    self->cut_high[i] > m[12u + 2u * i] + (gdouble) self->land->half + 1e-3)
			return FALSE;
	}
	memcpy (low, self->cut_low, sizeof self->cut_low);
	memcpy (high, self->cut_high, sizeof self->cut_high);
	self->cut = TRUE;
	self->bodies_dirty = TRUE;
	return TRUE;
}

void
_lrg_landscape_component_set_ground_renderer (LrgLandscapeComponent *self,
                                              LrgGroundRenderer     *renderer)
{
	g_set_weak_pointer (&self->ground, renderer);
}

static void
lrg_landscape_component_dispose (GObject *object)
{
	g_clear_weak_pointer (&LRG_LANDSCAPE_COMPONENT (object)->ground);
	drop_land (LRG_LANDSCAPE_COMPONENT (object));
	G_OBJECT_CLASS (lrg_landscape_component_parent_class)->dispose (object);
}

static void
lrg_landscape_component_finalize (GObject *object)
{
	LrgLandscapeComponent *self = LRG_LANDSCAPE_COMPONENT (object);

	g_free (self->path);
	g_array_unref (self->instances);
	g_array_unref (self->nodes);
	g_array_unref (self->touched);
	g_array_unref (self->patches);
	g_array_unref (self->far);
	G_OBJECT_CLASS (lrg_landscape_component_parent_class)->finalize (object);
}

static void
lrg_landscape_component_get_property (GObject    *object,
                                      guint       prop_id,
                                      GValue     *value,
                                      GParamSpec *pspec)
{
	LrgLandscapeComponent *self = LRG_LANDSCAPE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_LANDSCAPE_PATH:  g_value_set_string (value, self->path); break;
	case PROP_GRASS_DENSITY:   g_value_set_float (value, self->grass_density); break;
	case PROP_GRASS_DISTANCE:  g_value_set_float (value, self->grass_distance); break;
	case PROP_DETAIL_DISTANCE: g_value_set_float (value, self->detail_distance); break;
	case PROP_WIND:            g_value_take_string (value, _lrg_groom_numbers_to_text (self->wind, 3)); break;
	case PROP_FLUTTER:         g_value_set_float (value, self->flutter); break;
	case PROP_CAST_SHADOWS:    g_value_set_boolean (value, self->cast_shadows); break;
	case PROP_CLOUD_COVER:     g_value_set_float (value, self->cloud_cover); break;
	case PROP_CLOUD_SHADOW:    g_value_set_float (value, self->cloud_shadow); break;
	case PROP_LAYER:           g_value_set_int (value, self->layer); break;
	case PROP_SOLID:           g_value_set_boolean (value, self->solid); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

void
_lrg_landscape_component_blow (LrgLandscapeComponent *self,
                               const gfloat          *wind,
                               gfloat                 shake)
{
	memcpy (self->wind, wind, sizeof self->wind);
	self->shake = shake;
}

static void
lrg_landscape_component_set_property (GObject      *object,
                                      guint         prop_id,
                                      const GValue *value,
                                      GParamSpec   *pspec)
{
	LrgLandscapeComponent *self = LRG_LANDSCAPE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_LANDSCAPE_PATH:
		if (!g_set_str (&self->path, g_value_get_string (value)))
			return;
		drop_land (self);
		break;
	case PROP_GRASS_DENSITY:   self->grass_density = g_value_get_float (value); break;
	case PROP_GRASS_DISTANCE:  self->grass_distance = g_value_get_float (value); break;
	case PROP_DETAIL_DISTANCE: self->detail_distance = g_value_get_float (value); break;
	case PROP_WIND:
	{
		g_autoptr(GArray) numbers = g_array_new (FALSE, TRUE, sizeof (gfloat));

		if (g_value_get_string (value) != NULL &&
		    (!_lrg_groom_numbers_from_text (g_value_get_string (value), numbers) || numbers->len != 3))
		{
			g_warning ("landscape3d: wind is three numbers, \"x y z\", not \"%s\"", g_value_get_string (value));
			return;
		}
		g_array_set_size (numbers, 3);
		memcpy (self->wind, numbers->data, sizeof self->wind);
		memcpy (self->wave, self->wind, sizeof self->wave);
		break;
	}
	case PROP_FLUTTER:         self->flutter = g_value_get_float (value); break;
	case PROP_CAST_SHADOWS:    self->cast_shadows = g_value_get_boolean (value); break;
	case PROP_CLOUD_COVER:     self->cloud_cover = g_value_get_float (value); break;
	case PROP_CLOUD_SHADOW:    self->cloud_shadow = g_value_get_float (value); break;
	case PROP_LAYER:           self->layer = g_value_get_int (value); break;
	case PROP_SOLID:           self->solid = g_value_get_boolean (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	g_object_notify_by_pspec (object, pspec);
}

static void
lrg_landscape_component_class_init (LrgLandscapeComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->dispose = lrg_landscape_component_dispose;
	object_class->finalize = lrg_landscape_component_finalize;
	object_class->get_property = lrg_landscape_component_get_property;
	object_class->set_property = lrg_landscape_component_set_property;
	component_class->collect_render = lrg_landscape_component_collect_render;
	component_class->update = lrg_landscape_component_update;
	component_class->detached_entity = lrg_landscape_component_detached;
	component_class->world_entered = lrg_landscape_component_world_entered;
	component_class->world_exited = lrg_landscape_component_world_exited;
	component_class->attached_entity = lrg_landscape_component_attached;

	/**
	 * LrgLandscapeComponent:landscape-path:
	 *
	 * The `.landscape.yaml` file, read when the component joins an entity.
	 *
	 * Since: 0.34
	 */
	properties[PROP_LANDSCAPE_PATH] = g_param_spec_string ("landscape-path", NULL, "Landscape file", NULL, rw);

	/**
	 * LrgLandscapeComponent:grass-density:
	 *
	 * How much grass there is, 0 for none.  Multiplied by
	 * #LrgRenderQuality:foliage-density.
	 *
	 * Since: 0.34
	 */
	properties[PROP_GRASS_DENSITY] = g_param_spec_float ("grass-density", NULL, "How much grass there is", 0.0f, 1.0f, 1.0f, rw);

	/**
	 * LrgLandscapeComponent:grass-distance:
	 *
	 * How far away there still is grass; 1 for some 95 units.  Multiplied by
	 * #LrgRenderQuality:foliage-distance.
	 *
	 * Since: 0.34
	 */
	properties[PROP_GRASS_DISTANCE] = g_param_spec_float ("grass-distance", NULL, "How far grass is drawn", 0.0f, 4.0f, 1.0f, rw);

	/**
	 * LrgLandscapeComponent:detail-distance:
	 *
	 * How far away trees are meshes and not pictures; 1 for some four and a
	 * half times their height.  Multiplied by
	 * #LrgRenderQuality:foliage-distance.
	 *
	 * Since: 0.34
	 */
	properties[PROP_DETAIL_DISTANCE] =
		g_param_spec_float ("detail-distance", NULL, "How far trees are meshes", 0.05f, 10.0f, 1.0f, rw);

	/**
	 * LrgLandscapeComponent:wind:
	 *
	 * The velocity of the wind in the world as "x y z", in units (metres) a
	 * second as for #LrgPersonComponent:wind and lrg_cloth_set_wind(); some 9
	 * is a fresh breeze.  Grass and leaves lean that way and clouds drift with
	 * it, both along the ground: y does nothing here.  %NULL for none.
	 *
	 * Since: 0.34
	 */
	properties[PROP_WIND] = g_param_spec_string ("wind", NULL, "Wind in units a second (x y z)", "3.5 0 1.5", rw);

	/**
	 * LrgLandscapeComponent:flutter:
	 *
	 * How much blades and leaves tremble, whatever the wind; 0 for not at all.
	 *
	 * Since: 0.34
	 */
	properties[PROP_FLUTTER] = g_param_spec_float ("flutter", NULL, "How much leaves tremble", 0.0f, 10.0f, 0.5f, rw);

	/**
	 * LrgLandscapeComponent:cast-shadows:
	 *
	 * Whether plants near the eye cast shadows.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CAST_SHADOWS] = g_param_spec_boolean ("cast-shadows", NULL, "Cast shadows", TRUE, rw);

	/**
	 * LrgLandscapeComponent:cloud-cover:
	 *
	 * How much of the sky is clouds whose shadows move over the land, and over
	 * everything else the renderer lights, with the wind.  0 for none.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CLOUD_COVER] = g_param_spec_float ("cloud-cover", NULL, "Clouds that cast shadows", 0.0f, 1.0f, 0.0f, rw);

	/**
	 * LrgLandscapeComponent:cloud-shadow:
	 *
	 * How dark their shadows are.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CLOUD_SHADOW] = g_param_spec_float ("cloud-shadow", NULL, "Darkness of their shadows", 0.0f, 1.0f, 0.45f, rw);

	/**
	 * LrgLandscapeComponent:layer:
	 *
	 * Render layer override 0 .. 31, or -1 for the entity's layer.
	 *
	 * Since: 0.34
	 */
	properties[PROP_LAYER] = g_param_spec_int ("layer", NULL, "Render layer (-1 entity)", -1, 31, -1, rw);

	/**
	 * LrgLandscapeComponent:solid:
	 *
	 * Whether the ground of the landscape is a static body: other things lie
	 * and drive on it.  Its middle has a sample each 25 cm, as it is drawn, and
	 * what is farther out one for each cell.  Plants have no body.  The land is
	 * neither turned nor scaled.  Off, it is only a picture.
	 *
	 * Since: 0.48
	 */
	properties[PROP_SOLID] = g_param_spec_boolean ("solid", NULL, "Other things meet the ground", FALSE, rw);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_landscape_component_init (LrgLandscapeComponent *self)
{
	self->grass_density = 1.0f;
	self->grass_distance = 1.0f;
	self->detail_distance = 1.0f;
	self->quality_density = 1.0f;
	self->quality_distance = 1.0f;
	self->wind[0] = 3.5f;
	self->wind[2] = 1.5f;
	memcpy (self->wave, self->wind, sizeof self->wave);
	self->flutter = 0.5f;
	self->shake = 1.0f;
	self->cast_shadows = TRUE;
	self->cloud_shadow = 0.45f;
	self->layer = -1;
	self->bodies[0] = self->bodies[1] = LRG_PHYSICS_NO_BODY;
	g_signal_connect (self, "notify::enabled", G_CALLBACK (enabled_changed), NULL);
	self->instances = g_array_new (FALSE, FALSE, sizeof (LandInstance));
	self->nodes = g_array_new (FALSE, FALSE, sizeof (Node));
	self->touched = g_array_new (FALSE, TRUE, sizeof (guint8));
	self->patches = g_array_new (FALSE, FALSE, sizeof (Patch));
	self->far = g_array_new (FALSE, FALSE, sizeof (LandInstance));
}

LrgLandscapeComponent *
lrg_landscape_component_new (const gchar *path)
{
	return (LrgLandscapeComponent *) g_object_new (LRG_TYPE_LANDSCAPE_COMPONENT, "landscape-path", path, NULL);
}

gboolean
lrg_landscape_component_height_at (LrgLandscapeComponent *self,
                                   gfloat                 x,
                                   gfloat                 z,
                                   gfloat                *out_y)
{
	LrgEntity3D *entity;
	gfloat       matrix[16] = { 0.0f };

	g_return_val_if_fail (LRG_IS_LANDSCAPE_COMPONENT (self), FALSE);
	g_return_val_if_fail (out_y != NULL, FALSE);

	*out_y = 0.0f;
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	if (get_land (self) == NULL)
		return FALSE;
	if (entity != NULL)
		lrg_entity3d_get_world_matrix (entity, matrix);
	if (!_lrg_land_height (self->land, x - matrix[12], z - matrix[14], out_y))
		return FALSE;
	*out_y += matrix[13];
	return TRUE;
}

guint
lrg_landscape_component_get_n_plants (LrgLandscapeComponent *self)
{
	guint n = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_LANDSCAPE_COMPONENT (self), 0);

	for (i = 0; get_land (self) != NULL && i < self->land->n_plants; i++)
		n += self->land->plants[i].n;
	return n;
}

void
lrg_landscape_component_get_drawn (LrgLandscapeComponent *self,
                                   guint                 *out_near,
                                   guint                 *out_far,
                                   guint                 *out_triangles)
{
	g_return_if_fail (LRG_IS_LANDSCAPE_COMPONENT (self));

	if (out_near != NULL)
		*out_near = self->n_near;
	if (out_far != NULL)
		*out_far = self->far->len;
	if (out_triangles != NULL)
		*out_triangles = self->n_triangles;
}
