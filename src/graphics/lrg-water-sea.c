/* lrg-water-sea.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Open water: squares of cells around the camera, each ring twice as coarse as
 * the one inside it, moved by the very waves that bodies ride on.  The water near
 * the player, the surf, the ground and the foam lie on them as textures.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#ifndef LIBREGNUM_COMPILATION
#define LIBREGNUM_COMPILATION
#endif
#include "graphics/lrg-water-sea-private.h"
#include "graphics/lrg-water-sea-glsl.h"
#include "graphics/lrg-draw-cull-private.h"
#include "graphics/lrg-raylib-free-private.h"
#include "core/lrg-math3d.h"
#include "lighting/lrg-shadow-renderer.h"
#include "lrg-log.h"

#define HALF        (48)        /* cells from the middle of a ring to its edge */
#define HOLE        (22)        /* what a finer ring surely covers */
#define MOST_RINGS  (14)
#define CAUSTIC_PIXELS (256)
#define CAUSTIC_CELLS  (128)
#define TILT_PIXELS    (256)

/* the material maps: raylib binds each to its own unit */
#define GROUND_MAP  (MATERIAL_MAP_ALBEDO)
#define SCENE_MAP   (MATERIAL_MAP_METALNESS)
#define RIPPLE_MAP  (MATERIAL_MAP_NORMAL)
#define DEPTH_MAP   (MATERIAL_MAP_ROUGHNESS)
#define NEAR_MAP    (MATERIAL_MAP_OCCLUSION)
#define FOAM_MAP    (MATERIAL_MAP_EMISSION)
#define SURF_MAP    (MATERIAL_MAP_HEIGHT)
#define CAUSTIC_MAP (MATERIAL_MAP_BRDF)

enum
{
	U_WAVE_COUNT, U_WAVES, U_SEA_LEVEL, U_HAS_GROUND, U_GROUND_MAP, U_GROUND_BASE, U_NEAR_MAP, U_SURF_MAP, U_FOAM_MAP,
	U_RING, U_INNER, U_EYE_REL, U_LIT, U_VIEW, U_FOAM_COLOR, U_HORIZON, U_ZENITH, U_SUN_DIR, U_GLINT, U_OPTICS,
	U_HAS_SCENE, U_SCREEN, U_VIEW_PROJ, U_INV_VIEW_PROJ, U_HAS_DEPTH, U_DEPTH_LIN, U_MARCHED, U_SURFACE_EX, U_RIPPLE,
	U_LINEAR, U_ABSORB, U_SCATTER, U_LIGHT_DOWN, U_CAUSTIC_SIZE, U_CAUSTIC_SHARE, U_DAYLIGHT, U_SURFACE_PLANE, U_LENS, U_BEND, U_HULL_COUNT, U_HULLS, U_HULL_WAY, U_SQUARE, U_SQUARES,
	N_UNIFORMS
};

static const gchar *const uniform_names[N_UNIFORMS] = {
	"waveCount", "waveTex", "seaLevel", "hasGround", "groundMap", "groundBase", "nearMap", "surfMap", "foamMap",
	"ring", "inner", "eyeRel", "lit", "viewPos", "foamColor", "skyHorizon", "skyZenith", "sunDir", "glintColor", "optics",
	"hasScene", "screenSize", "viewProj", "invViewProj", "hasDepth", "depthLin", "marched", "surfaceEx", "ripple",
	"outputLinear", "absorb", "scatter", "lightDown", "causticSize", "causticShare", "daylight", "surfacePlane", "lens", "bend", "hullCount", "hulls", "hullWay", "square", "squares"
};

typedef struct
{
	gboolean tried;
	gboolean ok;
	Shader   shader;
	Material material;
	gint     at[N_UNIFORMS];
	gint     scene_unit;
	gint     depth_unit;
	gint     ripple_unit;
	gint     caustic_unit;
	LrgLightSetSampleLocations light_locs;
	LrgLightSetFogLocations    fog_locs;
} SeaProgram;

/* A map on the card, as half floats. */
typedef struct
{
	Texture2D texture;
	guint     serial;
	gboolean  sent;
	gfloat    place[4];        /* corner from the origin, 1 / cell, cells; 0 cells: none */
} SeaTexture;

struct _WaterSea
{
	WaterSeaInput input;       /* its pointers are not good after setting */
	gboolean      set;
	SeaTexture    near;
	SeaTexture    foam;
	SeaTexture    surf;
	SeaTexture    ground;
	gfloat        ground_base; /* what its heights count from */
	guint         waves;       /* the picture of them */
	gboolean      waves_sent;
	guint16      *half;        /* waiting for the card: near, foam, surf, ground */
	GArray       *waiting[4];
	guint         size[4];

	SeaProgram    surface;
	SeaProgram    depth_only;
	SeaProgram    below;
	SeaProgram    lens;
	SeaProgram    caustic;
	SeaProgram    slopes;
	RenderTexture2D tilts;       /* slopes around the camera */
	gfloat        squares[3][4];
	gboolean      tilts_tried;
	Mesh          core[4];     /* quarters */
	Mesh          ring[4];
	Mesh          net;
	gboolean      meshes;
	RenderTexture2D caustics;
	guint         caustic_turn;
	gboolean      caustic_tried;
	gdouble       caustic_time;
};

WaterSea *
_lrg_water_sea_new (void)
{
	WaterSea *self = g_new0 (WaterSea, 1);
	guint     i;

	for (i = 0; i < 4; i++)
		self->waiting[i] = g_array_new (FALSE, FALSE, sizeof (guint16));
	self->caustic_time = -1.0;
	return self;
}

static void
program_drop (SeaProgram *p)
{
	if (p->ok && IsWindowReady ())
	{
		MemFree (p->material.maps);
		UnloadShader (p->shader);
	}
	else if (p->ok)
	{
		MemFree (p->material.maps);
		lrg_shader_free_cpu (&p->shader);
	}
	memset (p, 0, sizeof *p);
}

static void
mesh_drop (Mesh *mesh)
{
	if (IsWindowReady ())
		UnloadMesh (*mesh);
	else
		lrg_mesh_free_cpu (mesh);
	memset (mesh, 0, sizeof *mesh);
}

static void
texture_drop (SeaTexture *t)
{
	if (t->texture.id != 0 && IsWindowReady ())
		UnloadTexture (t->texture);
	memset (&t->texture, 0, sizeof t->texture);
	t->sent = FALSE;
}

void
_lrg_water_sea_release_gpu (WaterSea *self)
{
	guint i;

	program_drop (&self->surface);
	program_drop (&self->depth_only);
	program_drop (&self->below);
	program_drop (&self->lens);
	program_drop (&self->caustic);
	program_drop (&self->slopes);
	if (self->meshes)
	{
		for (i = 0; i < 4; i++)
		{
			mesh_drop (&self->core[i]);
			mesh_drop (&self->ring[i]);
		}
		mesh_drop (&self->net);
	}
	self->meshes = FALSE;
	texture_drop (&self->near);
	texture_drop (&self->foam);
	texture_drop (&self->surf);
	texture_drop (&self->ground);
	if (self->waves != 0 && IsWindowReady ())
		rlUnloadTexture (self->waves);
	self->waves = 0;
	self->waves_sent = FALSE;
	if (self->caustics.id != 0 && IsWindowReady ())
		UnloadRenderTexture (self->caustics);
	memset (&self->caustics, 0, sizeof self->caustics);
	self->caustic_tried = FALSE;
	self->caustic_time = -1.0;
	if (self->tilts.id != 0 && IsWindowReady ())
		UnloadRenderTexture (self->tilts);
	memset (&self->tilts, 0, sizeof self->tilts);
	self->tilts_tried = FALSE;
}

void
_lrg_water_sea_free (WaterSea *self)
{
	guint i;

	_lrg_water_sea_release_gpu (self);
	for (i = 0; i < 4; i++)
		g_array_unref (self->waiting[i]);
	g_free (self);
}

/* ==========================================================================
 * What comes in
 * ========================================================================== */

/* A number as half a float; what is too large or none becomes the largest or 0. */
static inline guint16
to_half (gfloat f)
{
	union { gfloat f; guint32 i; } u;
	guint32 sign;
	gint32  e;

	u.f = f;
	sign = (u.i >> 16) & 0x8000u;
	e = (gint32) ((u.i >> 23) & 0xffu) - 112;
	if (e >= 31)
		return (guint16) (f != f ? 0u : sign | 0x7bffu);
	if (e <= 0)
		return (guint16) (e < -10 ? sign : sign | (((u.i & 0x7fffffu) | 0x800000u) >> (14 - e)));
	return (guint16) (sign | ((guint32) e << 10) | ((u.i & 0x7fffffu) >> 13));
}

static void
take_map (WaterSea          *self,
          guint              which,
          SeaTexture        *t,
          const WaterSeaMap *map,
          guint              channels,
          gfloat             base)
{
	const gsize n = (gsize) map->n * map->n * channels;
	guint16    *to;
	gsize       i;

	if (map->data == NULL || map->n < 2)
	{
		t->place[3] = 0.0f;
		return;
	}
	t->place[0] = (gfloat) (map->corner[0] - self->input.origin[0]);
	t->place[1] = (gfloat) (map->corner[1] - self->input.origin[1]);
	t->place[2] = 1.0f / map->cell;
	t->place[3] = (gfloat) map->n;
	if (t->sent && t->serial == map->serial && self->size[which] == map->n)
		return;
	t->serial = map->serial;
	self->size[which] = map->n;
	g_array_set_size (self->waiting[which], (guint) n);
	to = (guint16 *) (gpointer) self->waiting[which]->data;
	for (i = 0; i < n; i++)
		to[i] = to_half (map->data[i] - (channels == 1 || i % channels == 0 ? base : 0.0f));
	t->sent = FALSE;
}

void
_lrg_water_sea_set (WaterSea            *self,
                    const WaterSeaInput *input)
{
	self->input = *input;
	self->input.n_waves = MIN (input->n_waves, (guint) WATER_SEA_WAVES);
	self->waves_sent = FALSE;
	take_map (self, 0, &self->near, &input->near, 1, 0.0f);
	take_map (self, 1, &self->foam, &input->foam, 1, 0.0f);
	take_map (self, 2, &self->surf, &input->surf, 4, input->level);
	/* Half floats have steps of half a metre at 600 m, so heights count from
	 * near the level.  Not from the level: with each tide all would be sent anew. */
	if (fabsf (input->level - self->ground_base) > 12.0f)
	{
		self->ground_base = floorf (input->level / 16.0f + 0.5f) * 16.0f;
		self->ground.sent = FALSE;
	}
	take_map (self, 3, &self->ground, &input->ground, 1, self->ground_base);
	if (self->ground.place[3] < 1.0f)
		self->input.has_ground = FALSE;
	self->set = TRUE;
}

static void
send_map (WaterSea   *self,
          guint       which,
          SeaTexture *t,
          guint       channels)
{
	const guint n = self->size[which];

	if (t->sent || t->place[3] < 1.0f)
		return;
	if (t->texture.id != 0 && t->texture.width != (gint) n)
		texture_drop (t);
	if (t->texture.id == 0)
	{
		t->texture.format = channels == 1 ? PIXELFORMAT_UNCOMPRESSED_R16 : PIXELFORMAT_UNCOMPRESSED_R16G16B16A16;
		t->texture.width = t->texture.height = (gint) n;
		t->texture.mipmaps = 1;
		t->texture.id = rlLoadTexture (self->waiting[which]->data, (gint) n, (gint) n, t->texture.format, 1);
		if (t->texture.id == 0)
		{
			t->place[3] = 0.0f;
			return;
		}
		SetTextureFilter (t->texture, TEXTURE_FILTER_BILINEAR);
		SetTextureWrap (t->texture, TEXTURE_WRAP_CLAMP);
	}
	else
		UpdateTexture (t->texture, self->waiting[which]->data);
	t->sent = TRUE;
}

/* ==========================================================================
 * Programs and meshes
 * ========================================================================== */

static gboolean
program_make (SeaProgram  *p,
              const gchar *vs,
              const gchar *fs)
{
	guint i;

	if (p->tried)
		return p->ok;
	if (!IsWindowReady ())
		return FALSE;
	p->tried = TRUE;
	p->shader = lrg_glsl_load_shader (vs, fs);
	if (p->shader.id == 0 || p->shader.id == rlGetShaderIdDefault ())
	{
		g_warning ("open water: a shader did not compile (GLSL 330 needed)");
		return FALSE;
	}
	for (i = 0; i < N_UNIFORMS; i++)
		p->at[i] = GetShaderLocation (p->shader, uniform_names[i]);
	p->scene_unit = GetShaderLocation (p->shader, "sceneTex");
	p->depth_unit = GetShaderLocation (p->shader, "depthTex");
	p->ripple_unit = GetShaderLocation (p->shader, "rippleTex");
	p->caustic_unit = GetShaderLocation (p->shader, "causticTex");
	p->shader.locs[SHADER_LOC_MAP_DIFFUSE + GROUND_MAP] = GetShaderLocation (p->shader, "groundTex");
	p->shader.locs[SHADER_LOC_MAP_DIFFUSE + SCENE_MAP] = p->scene_unit;
	p->shader.locs[SHADER_LOC_MAP_DIFFUSE + RIPPLE_MAP] = p->ripple_unit;
	p->shader.locs[SHADER_LOC_MAP_DIFFUSE + DEPTH_MAP] = p->depth_unit;
	p->shader.locs[SHADER_LOC_MAP_DIFFUSE + NEAR_MAP] = GetShaderLocation (p->shader, "nearTex");
	p->shader.locs[SHADER_LOC_MAP_DIFFUSE + FOAM_MAP] = GetShaderLocation (p->shader, "foamTex");
	p->shader.locs[SHADER_LOC_MAP_DIFFUSE + SURF_MAP] = GetShaderLocation (p->shader, "surfTex");
	p->shader.locs[SHADER_LOC_MAP_DIFFUSE + CAUSTIC_MAP] = p->caustic_unit;
	lrg_light_set_sample_locations (p->shader, &p->light_locs);
	lrg_light_set_fog_locations (p->shader, &p->fog_locs);
	p->material = LoadMaterialDefault ();
	p->material.shader = p->shader;
	p->ok = TRUE;
	return TRUE;
}

/* Cells [@x0, @x1) x [@z0, @z1), facing up, without those in the hole. */
static void
make_quarter (Mesh *mesh,
              gint  x0,
              gint  z0,
              gint  x1,
              gint  z1,
              gint  hole)
{
	const gint w = x1 - x0 + 1;
	const gint h = z1 - z0 + 1;
	gint       x, z;
	gint       t = 0;

	memset (mesh, 0, sizeof *mesh);
	mesh->vertexCount = w * h;
	mesh->vertices = MemAlloc ((guint) (w * h) * 3u * sizeof (gfloat));
	mesh->indices = MemAlloc ((guint) ((w - 1) * (h - 1)) * 6u * sizeof (gushort));
	for (z = 0; z < h; z++)
		for (x = 0; x < w; x++)
		{
			mesh->vertices[(z * w + x) * 3] = (gfloat) (x0 + x);
			mesh->vertices[(z * w + x) * 3 + 1] = 0.0f;
			mesh->vertices[(z * w + x) * 3 + 2] = (gfloat) (z0 + z);
		}
	for (z = 0; z < h - 1; z++)
		for (x = 0; x < w - 1; x++)
		{
			const gushort a = (gushort) (z * w + x);
			const gushort d = (gushort) (a + w);

			if (x0 + x >= -hole && x0 + x < hole && z0 + z >= -hole && z0 + z < hole)
				continue;
			mesh->indices[t++] = a;
			mesh->indices[t++] = d;
			mesh->indices[t++] = (gushort) (d + 1);
			mesh->indices[t++] = a;
			mesh->indices[t++] = (gushort) (d + 1);
			mesh->indices[t++] = (gushort) (a + 1);
		}
	mesh->triangleCount = t / 3;
	UploadMesh (mesh, FALSE);
}

static void
make_meshes (WaterSea *self)
{
	guint i;

	if (self->meshes)
		return;
	for (i = 0; i < 4; i++)
	{
		const gint x = i & 1u ? 0 : -HALF;
		const gint z = i & 2u ? 0 : -HALF;

		make_quarter (&self->core[i], x, z, x + HALF, z + HALF, 0);
		make_quarter (&self->ring[i], x, z, x + HALF, z + HALF, HOLE);
	}
	{
		const guint n = CAUSTIC_CELLS + 1;
		guint       x, y;
		guint       t = 0;
		Mesh       *m = &self->net;

		memset (m, 0, sizeof *m);
		m->vertexCount = (gint) (n * n);
		m->triangleCount = 2 * CAUSTIC_CELLS * CAUSTIC_CELLS;
		m->vertices = MemAlloc (n * n * 3u * sizeof (gfloat));
		m->indices = MemAlloc ((guint) m->triangleCount * 3u * sizeof (gushort));
		for (y = 0; y < n; y++)
			for (x = 0; x < n; x++)
			{
				m->vertices[(y * n + x) * 3] = -0.25f + 1.5f * (gfloat) x / CAUSTIC_CELLS;
				m->vertices[(y * n + x) * 3 + 1] = -0.25f + 1.5f * (gfloat) y / CAUSTIC_CELLS;
				m->vertices[(y * n + x) * 3 + 2] = 0.0f;
			}
		for (y = 0; y + 1 < n; y++)
			for (x = 0; x + 1 < n; x++)
			{
				const gushort a = (gushort) (y * n + x);

				m->indices[t++] = a;
				m->indices[t++] = (gushort) (a + 1);
				m->indices[t++] = (gushort) (a + n + 1);
				m->indices[t++] = a;
				m->indices[t++] = (gushort) (a + n + 1);
				m->indices[t++] = (gushort) (a + n);
			}
		UploadMesh (m, FALSE);
	}
	self->meshes = TRUE;
}

/* ==========================================================================
 * Numbers for the shaders
 * ========================================================================== */

static void
elements (const Matrix *m,
          gfloat       *v)
{
	v[0] = m->m0;   v[1] = m->m1;   v[2] = m->m2;   v[3] = m->m3;
	v[4] = m->m4;   v[5] = m->m5;   v[6] = m->m6;   v[7] = m->m7;
	v[8] = m->m8;   v[9] = m->m9;   v[10] = m->m10; v[11] = m->m11;
	v[12] = m->m12; v[13] = m->m13; v[14] = m->m14; v[15] = m->m15;
}

static Matrix
matrix_of (const gfloat *v)
{
	Matrix m;

	m.m0 = v[0];   m.m1 = v[1];   m.m2 = v[2];   m.m3 = v[3];
	m.m4 = v[4];   m.m5 = v[5];   m.m6 = v[6];   m.m7 = v[7];
	m.m8 = v[8];   m.m9 = v[9];   m.m10 = v[10]; m.m11 = v[11];
	m.m12 = v[12]; m.m13 = v[13]; m.m14 = v[14]; m.m15 = v[15];
	return m;
}

/* The view and the projection as one, and back. */
static void
view_matrices (Matrix *view_proj,
               Matrix *inverse)
{
	const Matrix a = rlGetMatrixModelview ();
	const Matrix b = rlGetMatrixProjection ();
	gfloat       x[16], y[16], o[16], inv[16];
	guint        i, j;

	elements (&a, x);
	elements (&b, y);
	for (i = 0; i < 4; i++)
		for (j = 0; j < 4; j++)
			o[i * 4 + j] = x[i * 4] * y[j] + x[i * 4 + 1] * y[4 + j] + x[i * 4 + 2] * y[8 + j] + x[i * 4 + 3] * y[12 + j];
	if (!lrg_math3d_invert (o, inv))
		memcpy (inv, o, sizeof inv);
	*view_proj = matrix_of (o);
	*inverse = matrix_of (inv);
}

static void
put (const SeaProgram *p,
     guint             which,
     const void       *value,
     gint              type)
{
	if (p->at[which] >= 0)
		SetShaderValue (p->shader, p->at[which], value, type);
}

static void
put_int (const SeaProgram *p,
         guint             which,
         gint              value)
{
	put (p, which, &value, SHADER_UNIFORM_INT);
}

static gfloat
to_linear (gfloat c)
{
	return powf (MAX (c, 0.0f), 2.2f);
}

static void bind_texture (const SeaProgram *p,
                          gint              location,
                          gint              slot,
                          guint             id);

/* The waves as a picture of two rows.  Of the units that are left the ninth is
 * nobody's where the driver has many; else that of lamps' shadows, which the
 * shaders here do not have. */
static void
put_wave_picture (WaterSea         *self,
                  const SeaProgram *p)
{
	const WaterSeaInput *in = &self->input;
	gfloat               rows[2 * WATER_SEA_WAVES * 4];

	if (p->at[U_WAVES] < 0)
		return;
	if (!self->waves_sent)
	{
		memcpy (rows, in->a, sizeof in->a);
		memcpy (rows + WATER_SEA_WAVES * 4, in->b, sizeof in->b);
		if (self->waves == 0)
			self->waves = rlLoadTexture (rows, WATER_SEA_WAVES, 2, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, 1);
		else
			rlUpdateTexture (self->waves, 0, 0, WATER_SEA_WAVES, 2, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, rows);
		self->waves_sent = self->waves != 0;
	}
	bind_texture (p, p->at[U_WAVES], lrg_light_set_has_all_units_private () ? 9 : LRG_SHADOW_POINT_UNIT, self->waves);
	rlActiveTextureSlot (0);
}

/* The waves and the maps on them. */
static void
put_waves (WaterSea         *self,
           const SeaProgram *p,
           const gfloat     *eye)
{
	const WaterSeaInput *in = &self->input;
	const gfloat         level[4] = { in->level, in->lift, in->significant, in->breaks };
	const gfloat         rel[4] = { (gfloat) (eye[0] - in->origin[0]), (gfloat) (eye[2] - in->origin[1]), (gfloat) in->origin[0], (gfloat) in->origin[1] };

	put_wave_picture (self, p);
	/* without the picture the water is flat */
	put_int (p, U_WAVE_COUNT, self->waves != 0 ? (gint) in->n_waves : 0);
	put (p, U_SEA_LEVEL, level, SHADER_UNIFORM_VEC4);
	put (p, U_EYE_REL, rel, SHADER_UNIFORM_VEC4);
	put_int (p, U_HAS_GROUND, in->has_ground ? 1 : 0);
	put (p, U_GROUND_MAP, self->ground.place, SHADER_UNIFORM_VEC4);
	put (p, U_GROUND_BASE, &self->ground_base, SHADER_UNIFORM_FLOAT);
	put (p, U_NEAR_MAP, self->near.place, SHADER_UNIFORM_VEC4);
	put (p, U_SURF_MAP, self->surf.place, SHADER_UNIFORM_VEC4);
	put (p, U_FOAM_MAP, self->foam.place, SHADER_UNIFORM_VEC4);
	put_int (p, U_HULL_COUNT, (gint) MIN (in->n_hulls, 8u));
	if (in->n_hulls > 0 && p->at[U_HULLS] >= 0)
	{
		SetShaderValueV (p->shader, p->at[U_HULLS], in->hulls, SHADER_UNIFORM_VEC4, (gint) MIN (in->n_hulls, 8u));
		SetShaderValueV (p->shader, p->at[U_HULL_WAY], in->hull_way, SHADER_UNIFORM_VEC4, (gint) MIN (in->n_hulls, 8u));
	}
}

static gfloat
caustic_size (const WaterSea *self)
{
	(void) self;
	return 4.0f;
}

/* What the water does to light. */
static void plane_at (WaterSea *self, const gfloat *eye, gfloat *out);

static void
put_water (WaterSea           *self,
           const SeaProgram   *p,
           const WaterSeaLook *look)
{
	const WaterSeaInput *in = &self->input;
	gfloat               down[4];
	gfloat               day[3];
	gfloat               size = caustic_size (self);
	gfloat               share;
	gfloat               len;
	guint                k;

	/* the sun's way in the water (Snell) */
	memcpy (down, look->sun_dir, 3 * sizeof (gfloat));
	len = sqrtf (down[0] * down[0] + down[1] * down[1] + down[2] * down[2]);
	len = len > 1e-6f ? len : 1.0f;
	down[0] /= len * in->refraction;
	down[2] /= len * in->refraction;
	share = CLAMP (-down[1] / len * 1.6f, 0.0f, 0.8f);
	down[1] = -sqrtf (MAX (1.0f - down[0] * down[0] - down[2] * down[2], 0.1f));
	/* how much of the light is the sun's */
	down[3] = share * MIN (look->sun_color[0] + look->sun_color[1], 1.0f);
	for (k = 0; k < 3; k++)
		day[k] = 0.6f * to_linear (look->horizon[k]) + 0.6f * to_linear (look->zenith[k]) + 1.2f * share * to_linear (look->sun_color[k]);
	put (p, U_ABSORB, in->absorb, SHADER_UNIFORM_VEC3);
	put (p, U_SCATTER, in->scatter, SHADER_UNIFORM_VEC3);
	put (p, U_LIGHT_DOWN, down, SHADER_UNIFORM_VEC4);
	put (p, U_CAUSTIC_SIZE, &size, SHADER_UNIFORM_FLOAT);
	share = self->caustics.id != 0 ? in->caustics : 0.0f;
	put (p, U_CAUSTIC_SHARE, &share, SHADER_UNIFORM_FLOAT);
	put (p, U_DAYLIGHT, day, SHADER_UNIFORM_VEC3);
	put (p, U_GLINT, look->sun_color, SHADER_UNIFORM_VEC3);
	put_int (p, U_LINEAR, look->lights != NULL && lrg_light_set_get_output_linear (look->lights) ? 1 : 0);
}

/* ==========================================================================
 * Caustics
 * ========================================================================== */

static const gfloat caustic_depths[4] = { 0.5f, 2.0f, 8.0f, 32.0f };

static void
draw_caustics (WaterSea           *self,
               const WaterSeaLook *look)
{
	const guint  before = rlGetActiveFramebuffer ();
	const gint   width = rlGetFramebufferWidth ();
	const gint   height = rlGetFramebufferHeight ();
	const Matrix projection = rlGetMatrixProjection ();
	const Matrix modelview = rlGetMatrixModelview ();
	const guint  first = self->caustic_time < 0.0 ? 0u : self->caustic_turn++ % 4u;
	const guint  last = self->caustic_time < 0.0 ? 4u : first + 1u;
	guint        slice;

	if (!(self->input.caustics > 0.0f) || look->ripples.id == 0 || self->input.time == self->caustic_time)
		return;
	if (self->caustics.id == 0)
	{
		if (self->caustic_tried)
			return;
		self->caustic_tried = TRUE;
		self->caustics = LoadRenderTextureEx (CAUSTIC_PIXELS, CAUSTIC_PIXELS, PIXELFORMAT_UNCOMPRESSED_R16G16B16A16);
		if (self->caustics.id != 0 && !rlFramebufferComplete (self->caustics.id))
		{
			UnloadRenderTexture (self->caustics);
			memset (&self->caustics, 0, sizeof self->caustics);
		}
		rlEnableFramebuffer (before);
		if (self->caustics.id == 0)
			return;
		SetTextureWrap (self->caustics.texture, TEXTURE_WRAP_REPEAT);
	}
	if (!program_make (&self->caustic, caustic_vs, caustic_fs))
		return;
	rlDrawRenderBatchActive ();
	rlEnableFramebuffer (self->caustics.id);
	rlViewport (0, 0, CAUSTIC_PIXELS, CAUSTIC_PIXELS);
	rlDisableDepthTest ();
	rlDisableBackfaceCulling ();
	rlEnableColorBlend ();
	rlSetBlendMode (RL_BLEND_ADD_COLORS);
	rlClearColor (0, 0, 0, 0);
	self->caustic.material.maps[RIPPLE_MAP].texture = look->ripples;
	for (slice = first; slice < last; slice++)
	{
		const gfloat bend[4] = { self->input.ripples,
			                     /* no further than the net goes over the square, or light is lost */
			                     MIN (caustic_depths[slice] * (1.0f - 1.0f / self->input.refraction) / caustic_size (self), 0.15f / MAX (self->input.ripples, 0.01f)),
			                     (gfloat) fmod (self->input.time * 0.7, 1000.0), CAUSTIC_PIXELS };

		rlColorMask (slice == 0, slice == 1, slice == 2, slice == 3);
		rlClearScreenBuffers ();
		rlEnableShader (self->caustic.shader.id);
		put (&self->caustic, U_BEND, bend, SHADER_UNIFORM_VEC4);
		{
			const gfloat one[16] = { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };

			DrawMesh (self->net, self->caustic.material, matrix_of (one));
		}
	}
	rlColorMask (TRUE, TRUE, TRUE, TRUE);
	rlSetBlendMode (BLEND_ALPHA);
	rlEnableBackfaceCulling ();
	rlEnableDepthTest ();
	rlEnableFramebuffer (before);
	rlViewport (0, 0, width, height);
	rlSetMatrixProjection (projection);
	rlSetMatrixModelview (modelview);
	self->caustic.material.maps[RIPPLE_MAP].texture = (Texture2D){ 0 };
	GenTextureMipmaps (&self->caustics.texture);
	SetTextureFilter (self->caustics.texture, TEXTURE_FILTER_TRILINEAR);
	self->caustic_time = self->input.time;
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

static void draw_full    (void);

/* The slopes near the camera, some 30 m around it. */
static void
draw_tilts (WaterSea     *self,
            const gfloat *eye)
{
	const guint  before = rlGetActiveFramebuffer ();
	const gint   width = rlGetFramebufferWidth ();
	const gint   height = rlGetFramebufferHeight ();
	const Matrix projection = rlGetMatrixProjection ();
	const Matrix modelview = rlGetMatrixModelview ();
	/* the shortest wave gets eight pixels */
	gdouble      texel = 0.1;
	guint        i;

	memset (self->squares, 0, sizeof self->squares);
	if (self->input.n_waves < 8)
		return;
	if (self->tilts.id == 0)
	{
		if (self->tilts_tried)
			return;
		self->tilts_tried = TRUE;
		self->tilts = LoadRenderTextureEx (3 * TILT_PIXELS, TILT_PIXELS, PIXELFORMAT_UNCOMPRESSED_R16G16B16A16);
		if (self->tilts.id != 0 && !rlFramebufferComplete (self->tilts.id))
		{
			UnloadRenderTexture (self->tilts);
			memset (&self->tilts, 0, sizeof self->tilts);
		}
		rlEnableFramebuffer (before);
		if (self->tilts.id == 0)
			return;
		SetTextureFilter (self->tilts.texture, TEXTURE_FILTER_BILINEAR);
		SetTextureWrap (self->tilts.texture, TEXTURE_WRAP_CLAMP);
	}
	if (!program_make (&self->slopes, full_vs, slopes_fs))
		return;
	rlEnableFramebuffer (self->tilts.id);
	rlEnableShader (self->slopes.shader.id);
	put_waves (self, &self->slopes, eye);
	for (i = 0; i < 3; i++)
	{
		const gdouble half = 0.5 * TILT_PIXELS * texel;
		const gfloat  square[4] = { (gfloat) (floor ((eye[0] - self->input.origin[0]) / texel) * texel - half),
			                        (gfloat) (floor ((eye[2] - self->input.origin[1]) / texel) * texel - half), (gfloat) texel, (gfloat) (i * TILT_PIXELS) };

		rlViewport ((gint) (i * TILT_PIXELS), 0, TILT_PIXELS, TILT_PIXELS);
		put (&self->slopes, U_SQUARE, square, SHADER_UNIFORM_VEC4);
		draw_full ();
		memcpy (self->squares[i], square, sizeof square);
		self->squares[i][2] = (gfloat) (1.0 / texel);
		texel *= 2.0;
	}
	rlDisableShader ();
	rlEnableFramebuffer (before);
	rlViewport (0, 0, width, height);
	rlSetMatrixProjection (projection);
	rlSetMatrixModelview (modelview);
}

static void
draw_rings (WaterSea     *self,
            SeaProgram   *p,
            const gfloat *eye)
{
	const WaterSeaInput *in = &self->input;
	const gfloat         one[16] = { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };
	LrgDrawFrustum       frustum;
	const gboolean       cull = lrg_draw_cull_frustum_current (&frustum);
	const gfloat         rise = 1.2f * 2.5f * in->significant + 2.0f;
	gfloat               inner[4] = { 0.0f, 0.0f, -1.0f, 0.0f };
	gdouble              cell = MAX (in->cell, 0.01f);
	guint                i;
	guint                q;

	/* from far above the finest rings are not seen */
	while (cell * HALF < 0.35 * fabs (eye[1] - in->level) && cell * HALF < in->radius)
		cell *= 2.0;
	for (i = 0; i < MOST_RINGS; i++)
	{
		/* on points of the next ring, so that the two fit */
		const gdouble step = 2.0 * cell;
		const gdouble mx = floor ((eye[0] - in->origin[0]) / step + 0.5) * step;
		const gdouble mz = floor ((eye[2] - in->origin[1]) / step + 0.5) * step;
		const gfloat  ring[4] = { (gfloat) mx, (gfloat) mz, (gfloat) cell, HALF };
		const gdouble half = cell * HALF;

		rlEnableShader (p->shader.id);
		put (p, U_RING, ring, SHADER_UNIFORM_VEC4);
		put (p, U_INNER, inner, SHADER_UNIFORM_VEC4);
		for (q = 0; q < 4; q++)
		{
			if (cull)
			{
				const gfloat x0 = (gfloat) (in->origin[0] + mx - (q & 1u ? 0.0 : half)) - rise;
				const gfloat z0 = (gfloat) (in->origin[1] + mz - (q & 2u ? 0.0 : half)) - rise;
				const gfloat lo[3] = { x0, in->level - rise, z0 };
				const gfloat hi[3] = { x0 + (gfloat) half + 2.0f * rise, in->level + rise, z0 + (gfloat) half + 2.0f * rise };

				if (!lrg_draw_cull_frustum_box_visible (&frustum, lo, hi))
					continue;
			}
			DrawMesh (i == 0 ? self->core[q] : self->ring[q], p->material, matrix_of (one));
		}
		if (half >= in->radius)
			break;
		inner[0] = ring[0];
		inner[1] = ring[1];
		inner[2] = (gfloat) half;
		cell *= 2.0;
	}
}

static void
send_maps (WaterSea *self)
{
	send_map (self, 0, &self->near, 1);
	send_map (self, 1, &self->foam, 1);
	send_map (self, 2, &self->surf, 4);
	send_map (self, 3, &self->ground, 1);
}

static void
set_maps (WaterSea   *self,
          SeaProgram *p)
{
	const Texture2D none = { 0 };

	p->material.maps[NEAR_MAP].texture = self->near.place[3] >= 1.0f ? self->near.texture : none;
	p->material.maps[FOAM_MAP].texture = self->foam.place[3] >= 1.0f ? self->foam.texture : none;
	p->material.maps[SURF_MAP].texture = self->surf.place[3] >= 1.0f ? self->surf.texture : none;
	p->material.maps[GROUND_MAP].texture = self->ground.place[3] >= 1.0f ? self->ground.texture : none;
}

gboolean
_lrg_water_sea_draw (WaterSea           *self,
                     const WaterSeaLook *look,
                     const gfloat       *eye)
{
	SeaProgram      *p = &self->surface;
	const Matrix     projection = rlGetMatrixProjection ();
	Matrix           view_proj, inverse;
	LrgEnvironment  *lit_env;
	gfloat           lin[3];
	gfloat           screen[2];
	gfloat           surface[3];
	gfloat           ripple[4];
	gint             unit;
	const Texture2D  none = { 0 };
	gfloat           plane[4];

	if (!self->set || !program_make (p, sea_vs, sea_fs))
		return FALSE;
	rlDrawRenderBatchActive ();
	make_meshes (self);
	send_maps (self);
	draw_caustics (self, look);
	draw_tilts (self, eye);

	view_matrices (&view_proj, &inverse);
	rlEnableShader (p->shader.id);
	put_waves (self, p, eye);
	if (p->at[U_SQUARES] >= 0)
		SetShaderValueV (p->shader, p->at[U_SQUARES], self->squares, SHADER_UNIFORM_VEC4, 3);
	put_water (self, p, look);
	put (p, U_VIEW, eye, SHADER_UNIFORM_VEC3);
	/* the depth of the eye is the same here and in the water it looks through */
	plane_at (self, eye, plane);
	put (p, U_SURFACE_PLANE, plane, SHADER_UNIFORM_VEC4);
	put (p, U_FOAM_COLOR, look->foam_color, SHADER_UNIFORM_VEC3);
	put (p, U_HORIZON, look->horizon, SHADER_UNIFORM_VEC3);
	put (p, U_ZENITH, look->zenith, SHADER_UNIFORM_VEC3);
	put (p, U_SUN_DIR, look->sun_dir, SHADER_UNIFORM_VEC3);
	put (p, U_OPTICS, look->optics, SHADER_UNIFORM_VEC4);
	put_int (p, U_HAS_SCENE, look->scene.id != 0 ? 1 : 0);
	put_int (p, U_HAS_DEPTH, look->scene.id != 0 && look->depth.id != 0 ? 1 : 0);
	put_int (p, U_MARCHED, look->marched ? 1 : 0);
	screen[0] = (gfloat) rlGetFramebufferWidth ();
	screen[1] = (gfloat) rlGetFramebufferHeight ();
	put (p, U_SCREEN, screen, SHADER_UNIFORM_VEC2);
	lin[0] = projection.m10;
	lin[1] = projection.m14;
	lin[2] = projection.m15 > 0.5f ? 1.0f : 0.0f;
	put (p, U_DEPTH_LIN, lin, SHADER_UNIFORM_VEC3);
	surface[0] = look->env_reflection;
	surface[1] = MAX (look->roughness, 0.05f);
	surface[2] = self->input.refraction;
	put (p, U_SURFACE_EX, surface, SHADER_UNIFORM_VEC3);
	ripple[0] = look->ripples.id != 0 ? self->input.ripples : 0.0f;
	ripple[1] = 1.0f / 5.0f;
	ripple[2] = (gfloat) fmod (self->input.time * 0.35, 1000.0);
	ripple[3] = look->scene_mips > 1 ? 7.0f : 0.0f;
	put (p, U_RIPPLE, ripple, SHADER_UNIFORM_VEC4);
	if (p->at[U_VIEW_PROJ] >= 0)
		rlSetUniformMatrix (p->at[U_VIEW_PROJ], view_proj);
	if (p->at[U_INV_VIEW_PROJ] >= 0)
		rlSetUniformMatrix (p->at[U_INV_VIEW_PROJ], inverse);
	put_int (p, U_LIT, lrg_light_set_upload_sample (look->lights, p->shader, &p->light_locs) ? 1 : 0);
	lrg_light_set_upload_fog (look->lights, p->shader, &p->fog_locs);

	set_maps (self, p);
	p->material.maps[SCENE_MAP].texture = look->scene;
	p->material.maps[DEPTH_MAP].texture = look->scene.id != 0 ? look->depth : none;
	p->material.maps[RIPPLE_MAP].texture = look->ripples;
	p->material.maps[CAUSTIC_MAP].texture = self->caustics.id != 0 ? self->caustics.texture : none;
	/* as LrgWaterSurface binds it: cube maps on units of their own */
	lit_env = look->lights != NULL ? lrg_light_set_get_environment (look->lights) : NULL;
	unit = lrg_light_set_hook_unit_first ();
	if (look->environment != lit_env && lrg_light_set_hook_unit_usable (unit + 12))
		unit += 12;
	lrg_environment_bind_private (look->env_reflection > 0.0f ? look->environment : NULL, p->shader.id, &unit);
	/* the ninth picture goes where raylib puts none */
	bind_texture (p, GetShaderLocation (p->shader, "slopeTex"), 11, self->tilts.id != 0 ? self->tilts.texture.id : rlGetTextureIdDefault ());
	rlActiveTextureSlot (0);

	rlDisableColorBlend ();
	rlDisableBackfaceCulling ();
	/* waves stand in front of each other */
	rlEnableDepthMask ();
	draw_rings (self, p, eye);
	rlEnableBackfaceCulling ();
	rlEnableColorBlend ();
	p->material.maps[SCENE_MAP].texture = none;
	p->material.maps[DEPTH_MAP].texture = none;
	return TRUE;
}

gboolean
_lrg_water_sea_draw_depth (WaterSea     *self,
                           const gfloat *eye)
{
	SeaProgram *p = &self->depth_only;

	if (!self->set || !program_make (p, sea_vs, sea_depth_fs))
		return FALSE;
	rlDrawRenderBatchActive ();
	make_meshes (self);
	send_maps (self);
	rlEnableShader (p->shader.id);
	put_waves (self, p, eye);
	put_int (p, U_LIT, 0);
	set_maps (self, p);
	rlDisableBackfaceCulling ();
	rlEnableDepthMask ();
	rlColorMask (FALSE, FALSE, FALSE, FALSE);
	draw_rings (self, p, eye);
	rlColorMask (TRUE, TRUE, TRUE, TRUE);
	rlEnableBackfaceCulling ();
	return TRUE;
}

static void
bind_texture (const SeaProgram *p,
              gint              location,
              gint              slot,
              guint             id)
{
	if (location < 0)
		return;
	rlActiveTextureSlot (slot);
	rlEnableTexture (id);
	rlSetUniform (location, &slot, RL_SHADER_UNIFORM_INT, 1);
	(void) p;
}

static void
draw_full (void)
{
	rlDisableDepthTest ();
	rlDisableDepthMask ();
	rlDisableColorBlend ();
	rlDisableBackfaceCulling ();
	rlLoadDrawQuad ();
	rlEnableBackfaceCulling ();
	rlEnableColorBlend ();
	rlEnableDepthMask ();
	rlEnableDepthTest ();
}

/* The surface around the camera as a plane: height at the eye, and its slopes.
 * The ocean says what they are, with ground, surf and wakes, so that one is in
 * the water where the surface that is drawn goes over the eye. */
static void
plane_at (WaterSea     *self,
          const gfloat *eye,
          gfloat       *out)
{
	const WaterSeaInput *in = &self->input;
	/* the other eye of a headset, not another camera */
	const gfloat         dx = (gfloat) CLAMP (eye[0] - in->eye[0], -0.5, 0.5);
	const gfloat         dz = (gfloat) CLAMP (eye[2] - in->eye[1], -0.5, 0.5);

	out[0] = in->eye_plane[0];
	out[1] = in->eye_plane[1];
	out[2] = in->eye_plane[2] + out[0] * dx + out[1] * dz;
	out[3] = 0.0f;
}

gboolean
_lrg_water_sea_draw_below (WaterSea           *self,
                           const WaterSeaLook *look,
                           const gfloat       *eye)
{
	SeaProgram *p = &self->below;
	Matrix      view_proj, inverse;
	gfloat      plane[4];

	if (!self->set || look->scene.id == 0 || look->depth.id == 0)
		return FALSE;
	plane_at (self, eye, plane);
	/* the glass is some 10 cm from the eye */
	if (eye[1] - plane[2] > 0.5f || !program_make (p, full_vs, below_fs))
		return FALSE;
	rlDrawRenderBatchActive ();
	make_meshes (self);
	draw_caustics (self, look);
	view_matrices (&view_proj, &inverse);
	rlEnableShader (p->shader.id);
	put_water (self, p, look);
	put (p, U_VIEW, eye, SHADER_UNIFORM_VEC3);
	put (p, U_SURFACE_PLANE, plane, SHADER_UNIFORM_VEC4);
	if (p->at[U_INV_VIEW_PROJ] >= 0)
		rlSetUniformMatrix (p->at[U_INV_VIEW_PROJ], inverse);
	bind_texture (p, p->scene_unit, 0, look->scene.id);
	bind_texture (p, p->depth_unit, 1, look->depth.id);
	bind_texture (p, p->caustic_unit, 2, self->caustics.id != 0 ? self->caustics.texture.id : rlGetTextureIdDefault ());
	draw_full ();
	rlActiveTextureSlot (0);
	rlDisableTexture ();
	rlDisableShader ();
	return TRUE;
}

gboolean
_lrg_water_sea_draw_lens (WaterSea           *self,
                          const WaterSeaLook *look)
{
	SeaProgram *p = &self->lens;
	gfloat      lens[2];
	gfloat      screen[2];

	if (!self->set || !(self->input.lens > 0.0f) || look->scene.id == 0 || !program_make (p, full_vs, lens_fs))
		return FALSE;
	rlDrawRenderBatchActive ();
	lens[0] = MIN (self->input.lens, 1.0f);
	lens[1] = (gfloat) fmod (self->input.time, 1000.0);
	screen[0] = (gfloat) rlGetFramebufferWidth ();
	screen[1] = (gfloat) rlGetFramebufferHeight ();
	rlEnableShader (p->shader.id);
	put (p, U_LENS, lens, SHADER_UNIFORM_VEC2);
	put (p, U_SCREEN, screen, SHADER_UNIFORM_VEC2);
	bind_texture (p, p->scene_unit, 0, look->scene.id);
	draw_full ();
	rlActiveTextureSlot (0);
	rlDisableTexture ();
	rlDisableShader ();
	return TRUE;
}
