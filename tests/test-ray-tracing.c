/* test-ray-tracing.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ray traced reflections: LrgRayScene (search trees against trying every
 * triangle, simplified, moving and deforming meshes, a mesh that changes)
 * and what LrgWorld3DRenderer makes of it with
 * LrgRenderQuality:ray-tracing.
 *
 * GPU (only under the isolated X display, build-aux/xrun.sh): mirrors show
 * what is behind the camera, compared with LrgPathTracer; moving things
 * leave no trail in them; windows; what a frame says about it.
 * LRG_TEST_SHOTS=DIR saves the pictures, LRG_TEST_SIZE=LINES makes the ones
 * to look at larger.
 *
 * Links the static library: LrgRayScene is internal.
 */

#include <glib.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <string.h>

#include "../src/graphics/lrg-ray-scene-private.h"
#include "../src/world3d/lrg-world3d-renderer-private.h"
#include "../src/graphics/lrg-terrain-asset-private.h"
#include "../src/graphics/lrg-depth-prepass-private.h"

#define W (240)
#define H (136)

static gboolean gpu_ready = FALSE;

#define NEED_GPU() \
	do { \
		if (!gpu_ready) \
		{ \
			g_test_skip ("needs the isolated X display (build-aux/xrun.sh)"); \
			return; \
		} \
	} while (0)

/* ==========================================================================
 * The scene, on the processor
 * ========================================================================== */

typedef struct
{
	gfloat  *positions;
	guint16 *indices;
	guint    n_vertices;
	guint    n_indices;
} Soup;

/* A bumpy ball of 2 * @sides * @rings triangles. */
static Soup
ball (guint  sides,
      guint  rings,
      gfloat bumps)
{
	Soup  s;
	guint i, j, n = 0;

	s.n_vertices = (sides + 1) * (rings + 1);
	s.positions = g_new (gfloat, s.n_vertices * 3);
	s.indices = g_new (guint16, sides * rings * 6);
	for (j = 0; j <= rings; j++)
		for (i = 0; i <= sides; i++)
		{
			gfloat a = 2.0f * (gfloat) G_PI * (gfloat) (i % sides) / (gfloat) sides, t = (gfloat) G_PI * (gfloat) j / (gfloat) rings;
			gfloat r = 1.0f + bumps * sinf (5.0f * a) * sinf (t) * sinf (4.0f * t);
			gfloat *p = s.positions + (j * (sides + 1) + i) * 3;

			p[0] = r * sinf (t) * cosf (a);
			p[1] = r * cosf (t);
			p[2] = r * sinf (t) * sinf (a);
		}
	for (j = 0; j < rings; j++)
		for (i = 0; i < sides; i++)
		{
			guint a = j * (sides + 1) + i, b = a + sides + 1;
			const guint quad[6] = { a, a + 1, b, a + 1, b + 1, b };
			guint k;

			for (k = 0; k < 6; k++)
				s.indices[n++] = (guint16) quad[k];
		}
	s.n_indices = n;
	return s;
}

static void
soup_clear (Soup *s)
{
	g_free (s->positions);
	g_free (s->indices);
}

static LrgRayThing
thing_of (const Soup *s,
          guint64     shape,
          guint64     name,
          const gfloat *world)
{
	LrgRayThing t;

	memset (&t, 0, sizeof t);
	t.shape_key = shape;
	t.thing_key = name;
	t.revision = 1;
	t.shape.positions = s->positions;
	t.shape.indices = s->indices;
	t.shape.n_vertices = s->n_vertices;
	t.shape.n_indices = s->n_indices;
	memcpy (t.world, world, sizeof t.world);
	return t;
}

static gfloat
try_all (const LrgRayThing *things,
         guint              n,
         const gfloat      *o,
         const gfloat      *d,
         gfloat             longest,
         guint             *which)
{
	gfloat best = longest;
	guint  t, i, k;

	for (t = 0; t < n; t++)
		for (i = 0; i < things[t].shape.n_indices; i += 3)
		{
			gfloat p[3][3], e1[3], e2[3], q[3], s[3], w[3], det, u, v, at;

			for (k = 0; k < 3; k++)
				lrg_math3d_transform_point (things[t].world, things[t].shape.positions + things[t].shape.indices[i + k] * 3, p[k]);
			for (k = 0; k < 3; k++)
			{
				e1[k] = p[1][k] - p[0][k];
				e2[k] = p[2][k] - p[0][k];
				s[k] = o[k] - p[0][k];
			}
			q[0] = d[1] * e2[2] - d[2] * e2[1];
			q[1] = d[2] * e2[0] - d[0] * e2[2];
			q[2] = d[0] * e2[1] - d[1] * e2[0];
			det = e1[0] * q[0] + e1[1] * q[1] + e1[2] * q[2];
			if (det == 0.0f)
				continue;
			u = (s[0] * q[0] + s[1] * q[1] + s[2] * q[2]) / det;
			w[0] = s[1] * e1[2] - s[2] * e1[1];
			w[1] = s[2] * e1[0] - s[0] * e1[2];
			w[2] = s[0] * e1[1] - s[1] * e1[0];
			v = (d[0] * w[0] + d[1] * w[1] + d[2] * w[2]) / det;
			at = (e2[0] * w[0] + e2[1] * w[1] + e2[2] * w[2]) / det;
			if (u < 0.0f || v < 0.0f || u + v > 1.0f || at <= 0.0f || at >= best)
				continue;
			best = at;
			*which = t;
		}
	return best;
}

static const gfloat eye[3] = { 0.0f, 0.0f, 0.0f };

/* One frame of the scene; twice, so that what the workers made is in it. */
static void
frame (LrgRayScene       *scene,
       const LrgRayThing *things,
       guint              n)
{
	guint pass, i;

	for (pass = 0; pass < 2; pass++)
	{
		_lrg_ray_scene_begin (scene, eye, 100.0f, 50000, TRUE);
		for (i = 0; i < n; i++)
			_lrg_ray_scene_add (scene, &things[i]);
		_lrg_ray_scene_end (scene);
		g_assert_true (_lrg_ray_scene_wait (scene, 120000));
	}
}

static void
random_ray (GRand  *rand,
            gfloat *o,
            gfloat *d)
{
	gfloat len;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		o[k] = (gfloat) g_rand_double_range (rand, -12.0, 12.0);
		d[k] = (gfloat) g_rand_double_range (rand, -1.0, 1.0);
	}
	/* some along an axis */
	if (g_rand_int_range (rand, 0, 8) == 0)
		d[g_rand_int_range (rand, 0, 3)] = 0.0f;
	len = sqrtf (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	for (k = 0; k < 3; k++)
		d[k] /= len;
}

/* The trees find what trying every triangle finds. */
static void
check_rays (LrgRayScene       *scene,
            const LrgRayThing *things,
            guint              n,
            guint              rays,
            GRand             *rand)
{
	guint i, hits = 0;

	for (i = 0; i < rays; i++)
	{
		gfloat   o[3], d[3], t = 0.0f, best;
		guint    which = 0, thing = 0;
		gboolean hit;

		random_ray (rand, o, d);
		best = try_all (things, n, o, d, 60.0f, &which);
		hit = _lrg_ray_scene_trace_cpu (scene, o, d, 60.0f, &t, &thing);
		g_assert_cmpint (hit, ==, best < 60.0f);
		if (!hit)
			continue;
		hits++;
		g_assert_cmpfloat_with_epsilon (t, best, 0.002f + 1e-4f * best);
	}
	g_assert_cmpuint (hits, >, rays / 20);
}

static void
test_search (void)
{
	LrgRayScene      *scene = _lrg_ray_scene_new ();
	g_autoptr(GRand)  rand = g_rand_new_with_seed (7);
	Soup              shapes[3];
	LrgRayThing       things[40];
	LrgRaySceneStats  stats;
	guint             i, k;

	/* small enough to have no margin for the surface a ray starts on */
	shapes[0] = ball (3, 2, 0.0f);
	shapes[1] = ball (3, 2, 0.4f);
	shapes[2] = ball (2, 3, 0.2f);
	for (i = 0; i < G_N_ELEMENTS (things); i++)
	{
		gfloat at[3], turn[3], size[3], world[16];

		for (k = 0; k < 3; k++)
		{
			at[k] = (gfloat) g_rand_double_range (rand, -8.0, 8.0);
			turn[k] = (gfloat) g_rand_double_range (rand, -3.0, 3.0);
			size[k] = (gfloat) g_rand_double_range (rand, 0.3, 2.5);
		}
		lrg_math3d_compose (at, turn, size, world);
		things[i] = thing_of (&shapes[i % 3], i % 3 + 1, i + 100, world);
	}
	/* one alone, then all */
	frame (scene, things, 1);
	_lrg_ray_scene_get_stats (scene, &stats);
	g_assert_cmpuint (stats.things, ==, 1);
	frame (scene, things, G_N_ELEMENTS (things));
	_lrg_ray_scene_get_stats (scene, &stats);
	g_assert_cmpuint (stats.things, ==, 40);
	g_assert_cmpuint (stats.meshes, ==, 3);
	g_assert_cmpuint (stats.waiting, ==, 0);
	g_assert_cmpuint (stats.left_out, ==, 0);
	check_rays (scene, things, G_N_ELEMENTS (things), 3000, rand);
	/* they move */
	for (i = 0; i < G_N_ELEMENTS (things); i++)
		things[i].world[13] += 1.5f;
	frame (scene, things, G_N_ELEMENTS (things));
	check_rays (scene, things, G_N_ELEMENTS (things), 500, rand);
	/* an empty frame hits nothing */
	{
		const gfloat d[3] = { 0.0f, -1.0f, 0.0f };
		gfloat       t;

		frame (scene, NULL, 0);
		g_assert_false (_lrg_ray_scene_trace_cpu (scene, eye, d, 60.0f, &t, &i));
	}
	_lrg_ray_scene_free (scene);
	for (i = 0; i < 3; i++)
		soup_clear (&shapes[i]);
}

/* A mesh whose vertices move keeps its tree with other boxes; one that is
 * edited gets a new tree. */
static void
test_changes (void)
{
	LrgRayScene     *scene = _lrg_ray_scene_new ();
	Soup             s = ball (16, 10, 0.1f);
	gfloat           world[16];
	LrgRayThing      t;
	LrgRaySceneStats stats;
	guint            i, step;
	const gfloat     down[3] = { 0.0f, -1.0f, 0.0f };
	const gfloat     above[3] = { 0.13f, 20.0f, 0.07f };
	gfloat           at, best;
	guint            which;

	lrg_math3d_identity (world);
	t = thing_of (&s, 1, 1, world);
	t.deforms = TRUE;
	for (step = 0; step < 4; step++)
	{
		frame (scene, &t, 1);
		best = try_all (&t, 1, above, down, 60.0f, &which);
		g_assert_true (_lrg_ray_scene_trace_cpu (scene, above, down, 60.0f, &at, &which));
		g_assert_cmpfloat_with_epsilon (at, best, 0.002f);
		/* taller, and aside a little */
		for (i = 0; i < s.n_vertices; i++)
		{
			s.positions[i * 3 + 1] *= 1.7f;
			s.positions[i * 3] += 0.02f;
		}
		t.revision++;
	}
	/* the same number, a new shape under the same name */
	t.deforms = FALSE;
	frame (scene, &t, 1);
	best = try_all (&t, 1, above, down, 60.0f, &which);
	g_assert_true (_lrg_ray_scene_trace_cpu (scene, above, down, 60.0f, &at, &which));
	g_assert_cmpfloat_with_epsilon (at, best, 0.002f);
	/* what is asked for no more is forgotten */
	for (i = 0; i < 200; i++)
		frame (scene, NULL, 0);
	_lrg_ray_scene_get_stats (scene, &stats);
	g_assert_cmpuint (stats.meshes, ==, 0);
	_lrg_ray_scene_free (scene);
	soup_clear (&s);
}

/* More triangles than there may be: fewer in the trees, near the real ones. */
static void
test_budget (void)
{
	LrgRayScene     *scene = _lrg_ray_scene_new ();
	Soup             s = ball (200, 140, 0.05f);
	gfloat           world[16], at;
	LrgRayThing      things[24];
	LrgRaySceneStats stats;
	const gfloat     down[3] = { 0.0f, -1.0f, 0.0f };
	guint            i, which;

	/* 24 copies that do not know they are the same */
	for (i = 0; i < G_N_ELEMENTS (things); i++)
	{
		lrg_math3d_identity (world);
		world[12] = 3.0f * (gfloat) i;
		things[i] = thing_of (&s, i + 1, i + 1, world);
	}
	frame (scene, things, G_N_ELEMENTS (things));
	_lrg_ray_scene_get_stats (scene, &stats);
	g_test_message ("%u triangles of %u", stats.triangles, 24 * s.n_indices / 3);
	g_assert_cmpuint (stats.things + stats.left_out, ==, 24);
	g_assert_cmpuint (stats.triangles, <=, 50000);
	g_assert_cmpuint (stats.triangles, >, 20000);
	for (i = 0; i < 4; i++)
	{
		const gfloat above[3] = { 3.0f * (gfloat) i + 0.1f, 10.0f, 0.1f };

		g_assert_true (_lrg_ray_scene_trace_cpu (scene, above, down, 60.0f, &at, &which));
		g_assert_cmpuint (which, ==, i);
		g_assert_cmpfloat_with_epsilon (at, 9.0f, 0.08f);
	}
	_lrg_ray_scene_free (scene);
	soup_clear (&s);
}

/* A posed mesh that is exchanged for one with fewer vertices while the workers
 * are still busy: the old tree must not be moved by the new vertices. */
static void
test_exchange (void)
{
	LrgRayScene     *scene = _lrg_ray_scene_new ();
	Soup             many = ball (220, 160, 0.1f), few = ball (200, 140, 0.0f);
	gfloat           world[16], at;
	LrgRayThing      t, next;
	LrgRaySceneStats stats;
	const gfloat     down[3] = { 0.0f, -1.0f, 0.0f };
	const gfloat     above[3] = { 0.13f, 20.0f, 0.07f };
	guint            i, which;

	lrg_math3d_identity (world);
	t = thing_of (&many, 1, 1, world);
	t.deforms = TRUE;
	frame (scene, &t, 1);
	next = thing_of (&few, 1, 1, world);
	next.deforms = TRUE;
	/* the workers need longer for the new one than these frames take */
	for (i = 0; i < 6; i++)
	{
		g_autofree gfloat *exact = g_memdup2 (few.positions, (gsize) few.n_vertices * 3 * sizeof (gfloat));
		LrgRayThing        moved = next;

		/* no byte more than there are: a sanitizer sees the rest */
		moved.shape.positions = exact;
		moved.revision = 100 + i;
		_lrg_ray_scene_begin (scene, eye, 100.0f, 50000, FALSE);
		_lrg_ray_scene_add (scene, &moved);
		_lrg_ray_scene_end (scene);
		_lrg_ray_scene_get_stats (scene, &stats);
		g_assert_cmpuint (stats.things, ==, 1);
		g_assert_true (_lrg_ray_scene_trace_cpu (scene, above, down, 60.0f, &at, &which));
		/* one of the two balls, never a mixture */
		g_assert_cmpfloat (at, >, 18.5f);
		g_assert_cmpfloat (at, <, 19.6f);
	}
	frame (scene, &next, 1);
	_lrg_ray_scene_get_stats (scene, &stats);
	g_assert_cmpuint (stats.waiting, ==, 0);
	g_assert_true (_lrg_ray_scene_trace_cpu (scene, above, down, 60.0f, &at, &which));
	g_assert_cmpfloat_with_epsilon (at, 19.0f, 0.05f);
	_lrg_ray_scene_free (scene);
	soup_clear (&many);
	soup_clear (&few);
}

/* Hundreds of large meshes at once are handed to the workers in turns, and
 * one there was no room for gets it when others are gone. */
static void
test_turns (void)
{
	LrgRayScene     *scene = _lrg_ray_scene_new ();
	Soup             s = ball (200, 140, 0.05f);
	gfloat           world[16];
	LrgRayThing      things[120];
	LrgRaySceneStats stats;
	guint            i, k;

	for (i = 0; i < G_N_ELEMENTS (things); i++)
	{
		lrg_math3d_identity (world);
		world[12] = 0.5f * (gfloat) i;
		things[i] = thing_of (&s, i + 1, i + 1, world);
	}
	_lrg_ray_scene_begin (scene, eye, 100.0f, 1000000, FALSE);
	for (i = 0; i < G_N_ELEMENTS (things); i++)
		_lrg_ray_scene_add (scene, &things[i]);
	_lrg_ray_scene_end (scene);
	_lrg_ray_scene_get_stats (scene, &stats);
	g_assert_cmpuint (stats.waiting, ==, 120);
	/* those of one frame only */
	g_assert_true (_lrg_ray_scene_wait (scene, 240000));
	_lrg_ray_scene_begin (scene, eye, 100.0f, 1000000, TRUE);
	for (i = 0; i < G_N_ELEMENTS (things); i++)
		_lrg_ray_scene_add (scene, &things[i]);
	_lrg_ray_scene_end (scene);
	_lrg_ray_scene_get_stats (scene, &stats);
	g_assert_cmpuint (stats.things, >, 0);
	g_assert_cmpuint (stats.things, <, 60);
	g_assert_true (_lrg_ray_scene_wait (scene, 240000));
	_lrg_ray_scene_free (scene);

	/* no room for the last ones, then the first ones go */
	scene = _lrg_ray_scene_new ();
	for (k = 0; k < 3; k++)
	{
		_lrg_ray_scene_begin (scene, eye, 100.0f, 1000, TRUE);
		for (i = 0; i < G_N_ELEMENTS (things); i++)
			_lrg_ray_scene_add (scene, &things[i]);
		_lrg_ray_scene_end (scene);
		g_assert_true (_lrg_ray_scene_wait (scene, 240000));
	}
	_lrg_ray_scene_get_stats (scene, &stats);
	g_assert_cmpuint (stats.triangles, <=, 1100);
	g_assert_cmpuint (stats.things, <, 120);
	for (k = 0; k < 400; k++)
	{
		_lrg_ray_scene_begin (scene, eye, 100.0f, 1000, TRUE);
		_lrg_ray_scene_add (scene, &things[119]);
		_lrg_ray_scene_end (scene);
		g_assert_true (_lrg_ray_scene_wait (scene, 240000));
	}
	_lrg_ray_scene_get_stats (scene, &stats);
	g_assert_cmpuint (stats.things, ==, 1);
	_lrg_ray_scene_free (scene);
	soup_clear (&s);
}

/* ==========================================================================
 * Worlds
 * ========================================================================== */

static LrgEntity3D *
add_shape (LrgWorld3D       *world,
           LrgPrimitiveType  shape,
           gfloat            x,
           gfloat            y,
           gfloat            z,
           gfloat            sx,
           gfloat            sy,
           gfloat            sz,
           LrgMaterial      *material)
{
	LrgEntity3D              *entity = lrg_entity3d_new_with_name ("shape");
	LrgMeshRendererComponent *mesh = lrg_mesh_renderer_component_new_primitive (shape);

	lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (material));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (mesh));
	lrg_entity3d_set_position_xyz (entity, x, y, z);
	lrg_entity3d_set_scale_xyz (entity, sx, sy, sz);
	lrg_world3d_add_entity (world, entity);
	g_object_unref (mesh);
	g_object_unref (entity);
	return entity;
}

static LrgMaterial *
paint (gfloat r,
       gfloat g,
       gfloat b,
       gfloat metallic,
       gfloat roughness)
{
	LrgMaterial *m = lrg_material_new ();

	lrg_material_set_base_color (m, r, g, b, 1.0f);
	lrg_material_set_metallic (m, metallic);
	lrg_material_set_roughness (m, roughness);
	return m;
}

static void
add_sun (LrgWorld3D *world,
         gfloat      x,
         gfloat      y,
         gfloat      z,
         gfloat      intensity)
{
	GObject        *source = g_object_new (G_TYPE_OBJECT, NULL);
	LrgLight3DDesc  sun;

	lrg_light3d_desc_init (&sun);
	sun.kind = LRG_LIGHT3D_DIRECTIONAL;
	sun.direction[0] = x;
	sun.direction[1] = y;
	sun.direction[2] = z;
	sun.intensity = intensity;
	sun.cast_shadows = TRUE;
	lrg_world3d_register_light (world, source, &sun);
	g_object_set_data_full (G_OBJECT (world), "test-sun", source, g_object_unref);
}

static void
add_sky (LrgWorld3D *world,
         gfloat      grey)
{
	g_autoptr(LrgEnvironment) env = lrg_environment_new ();
	const gfloat              c[3] = { grey, grey, grey };

	lrg_environment_set_sky_source (env, LRG_ENVIRONMENT_SKY_GRADIENT);
	lrg_environment_set_gradient (env, c, c, c);
	lrg_environment_set_resolution (env, 32);
	lrg_world3d_set_environment (world, env);
}

static gint
lines (void)
{
	const gchar *asked = g_getenv ("LRG_TEST_SIZE");

	return asked != NULL ? CLAMP (atoi (asked), 64, 2160) : 2 * H;
}

static void
view_from (LrgWorld3DView *view,
           gint            height,
           gfloat          x,
           gfloat          y,
           gfloat          z,
           gfloat          tx,
           gfloat          ty,
           gfloat          tz)
{
	lrg_world3d_view_init (view, height * W / H, height);
	view->position[0] = x;
	view->position[1] = y;
	view->position[2] = z;
	view->target[0] = tx;
	view->target[1] = ty;
	view->target[2] = tz;
	view->fovy = 45.0f;
	view->near_plane = 0.1f;
	view->far_plane = 200.0f;
}

typedef struct
{
	guint8 *px;     /* RGBA, rows from the top */
	gint    w;
	gint    h;
} Pic;

static void
pic_clear (Pic *p)
{
	g_clear_pointer (&p->px, g_free);
}

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC (Pic, pic_clear)

static void
save (const Pic   *p,
      const gchar *name)
{
	const gchar *dir = g_getenv ("LRG_TEST_SHOTS");

	if (dir != NULL && name != NULL)
	{
		g_autofree gchar *path = g_strdup_printf ("%s/%s.png", dir, name);
		Image             out;

		out.data = p->px;
		out.width = p->w;
		out.height = p->h;
		out.mipmaps = 1;
		out.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
		ExportImage (out, path);
	}
}

/* Draws @frames frames of @world and reads the last back. */
static Pic
shoot (LrgWorld3DRenderer   *r,
       LrgWorld3D           *world,
       const LrgWorld3DView *view,
       guint                 frames,
       const gchar          *name)
{
	g_autoptr(GrlRenderTexture) target = grl_render_texture_new ((gint) view->width, (gint) view->height);
	g_autoptr(GrlTexture)       tex = NULL;
	g_autoptr(GrlImage)         image = NULL;
	const guint8               *data;
	gsize                       size = 0;
	guint                       i;
	gint                        y;
	Pic                         p;

	for (i = 0; i < frames; i++)
	{
		BeginDrawing ();
		grl_render_texture_begin (target);
		g_assert_true (lrg_world3d_renderer_render_view (r, world, view));
		grl_render_texture_end (target);
		EndDrawing ();
	}
	tex = grl_render_texture_get_texture (target);
	image = grl_texture_to_image (tex);
	p.w = (gint) view->width;
	p.h = (gint) view->height;
	data = grl_image_get_pixels (image, &size);
	g_assert_cmpuint (size, ==, (gsize) p.w * (gsize) p.h * 4);
	p.px = g_malloc (size);
	for (y = 0; y < p.h; y++)
		memcpy (p.px + (gsize) y * (gsize) p.w * 4, data + (gsize) (p.h - 1 - y) * (gsize) p.w * 4, (gsize) p.w * 4);
	save (&p, name);
	return p;
}

/* The same picture from the path tracer, without a curve. */
static Pic
trace (LrgWorld3D           *world,
       const LrgWorld3DView *view,
       gfloat                sky,
       const gchar          *name)
{
	g_autoptr(LrgPathTracer) pt = lrg_path_tracer_new ();
	g_autoptr(GError)        error = NULL;
	const gfloat             light = powf (sky, 2.2f);
	Pic                      p;
	gint                     x, y, k;

	lrg_path_tracer_settings_set_size (lrg_path_tracer_get_settings (pt), (gint) view->width, (gint) view->height);
	g_object_set (lrg_path_tracer_get_settings (pt), "samples", 64u, "threads", 4u, "denoise", FALSE, NULL);
	lrg_path_tracer_add_world (pt, world);
	lrg_path_tracer_set_sky_color (pt, light, light, light);
	lrg_path_tracer_set_view (pt, view, NULL);
	g_assert_true (lrg_path_tracer_render (pt, NULL, &error));
	g_assert_no_error (error);
	p.w = (gint) view->width;
	p.h = (gint) view->height;
	p.px = g_malloc ((gsize) p.w * (gsize) p.h * 4);
	for (y = 0; y < p.h; y++)
		for (x = 0; x < p.w; x++)
		{
			gfloat c[4];

			lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_COLOR), x, y, c);
			for (k = 0; k < 3; k++)
				p.px[(y * p.w + x) * 4 + k] = (guint8) (CLAMP (powf (MAX (c[k], 0.0f), 1.0f / 2.2f), 0.0f, 1.0f) * 255.0f + 0.5f);
			p.px[(y * p.w + x) * 4 + 3] = 255;
		}
	save (&p, name);
	return p;
}

/* The mean colour of a box around a point, 0 .. 255, as displayed. */
static void
mean_at (const Pic *p,
         gint       x,
         gint       y,
         gint       r,
         gfloat    *out)
{
	gint i, j, k;

	g_assert_true (x - r >= 0 && y - r >= 0 && x + r < p->w && y + r < p->h);
	out[0] = out[1] = out[2] = 0.0f;
	for (j = y - r; j <= y + r; j++)
		for (i = x - r; i <= x + r; i++)
			for (k = 0; k < 3; k++)
				out[k] += (gfloat) p->px[((gsize) j * (gsize) p->w + (gsize) i) * 4 + (gsize) k];
	for (k = 0; k < 3; k++)
		out[k] /= (gfloat) ((2 * r + 1) * (2 * r + 1));
}

static void
project (const LrgWorld3DView *view,
         gfloat                x,
         gfloat                y,
         gfloat                z,
         gint                 *px,
         gint                 *py)
{
	gfloat v[16], p[16], vp[16];
	gfloat cx, cy, cw;

	lrg_world3d_view_get_view_matrix (view, v);
	lrg_world3d_view_get_projection_matrix (view, p);
	lrg_math3d_multiply (p, v, vp);
	cx = vp[0] * x + vp[4] * y + vp[8] * z + vp[12];
	cy = vp[1] * x + vp[5] * y + vp[9] * z + vp[13];
	cw = vp[3] * x + vp[7] * y + vp[11] * z + vp[15];
	*px = (gint) ((cx / cw * 0.5f + 0.5f) * view->width);
	*py = (gint) ((0.5f - cy / cw * 0.5f) * view->height);
}

static LrgWorld3DRenderer *
renderer_with (const gchar *yaml)
{
	LrgWorld3DRenderer         *r = lrg_world3d_renderer_new ();
	g_autoptr(GError)           error = NULL;
	g_autoptr(LrgRenderQuality) q = lrg_render_quality_new_from_data (yaml, -1, &error);

	g_assert_no_error (error);
	lrg_world3d_renderer_set_quality (r, q);
	lrg_world3d_renderer_set_frame_time (r, 1000.0f / 60.0f);
	return r;
}

/* the light alone: no eye, no film */
#define PLAIN "bloom: 0, auto_exposure: false, exposure_compensation: 0, tone_map: none, sharpen: 0"

/* ==========================================================================
 * Without a window
 * ========================================================================== */

static void
test_quality (void)
{
	g_autoptr(LrgRenderQuality)   q = lrg_render_quality_new (LRG_RENDER_QUALITY_LEVEL_HIGH);
	g_autoptr(LrgWorld3DRenderer) r = lrg_world3d_renderer_new ();
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(GEnumClass)         modes = g_type_class_ref (LRG_TYPE_WORLD3D_RENDER_MODE);
	LrgWorld3DView                view;
	LrgRaySceneStats              stats;
	gboolean                      on = TRUE;
	const gchar                  *why = NULL;

	g_object_get (q, "ray-tracing", &on, NULL);
	g_assert_false (on);
	lrg_render_quality_set_level (q, LRG_RENDER_QUALITY_LEVEL_PHOTOREAL);
	g_object_get (q, "ray-tracing", &on, NULL);
	g_assert_true (on);
	g_assert_nonnull (g_enum_get_value_by_nick (modes, "rays"));

	lrg_world3d_renderer_set_headless (r, TRUE);
	lrg_world3d_renderer_set_quality (r, q);
	view_from (&view, H, 0.0f, 1.0f, 5.0f, 0.0f, 0.0f, 0.0f);
	lrg_world3d_renderer_render_view (r, world, &view);
	g_assert_true (lrg_world3d_renderer_get_feature (r, LRG_RENDER_FEATURE_RAY_TRACING, &why));
	g_object_set (q, "reflections", 0.0f, NULL);
	lrg_world3d_renderer_render_view (r, world, &view);
	g_assert_false (lrg_world3d_renderer_get_feature (r, LRG_RENDER_FEATURE_RAY_TRACING, &why));
	g_assert_cmpstr (why, ==, "it needs reflections");
	g_object_set (q, "ray-tracing", FALSE, NULL);
	lrg_world3d_renderer_render_view (r, world, &view);
	g_assert_false (lrg_world3d_renderer_get_feature (r, LRG_RENDER_FEATURE_RAY_TRACING, &why));
	g_assert_cmpstr (why, ==, "not asked for");
	lrg_render_quality_set_level (q, LRG_RENDER_QUALITY_LEVEL_PHOTOREAL);
	lrg_render_quality_revert (q, NULL);
	view.orthographic = TRUE;
	lrg_world3d_renderer_render_view (r, world, &view);
	g_assert_false (lrg_world3d_renderer_get_feature (r, LRG_RENDER_FEATURE_RAY_TRACING, &why));
	g_assert_cmpstr (why, ==, "an orthographic view");
	g_assert_false (_lrg_world3d_renderer_get_ray_stats (r, &stats));
}

/* A list keeps what is out of sight only when asked to. */
static void
test_keep (void)
{
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();
	g_autoptr(LrgMaterial) grey = paint (0.5f, 0.5f, 0.5f, 0.0f, 0.9f);
	LrgRenderList         *list = lrg_render_list_new ();
	LrgEntity3D           *e;
	guint                  n;

	lrg_camera3d_set_position_xyz (camera, 0.0f, 0.0f, 5.0f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 0.0f, 0.0f);
	add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, grey);
	e = add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, 0.0f, 20.0f, 1.0f, 1.0f, 1.0f, grey);
	g_object_set (lrg_entity3d_get_component (e, LRG_TYPE_MESH_RENDERER_COMPONENT), "cast-shadows", FALSE, NULL);
	lrg_world3d_collect_render (world, LRG_CAMERA (camera), list);
	g_assert_cmpuint (lrg_render_list_get_total_items (list), ==, 1);
	_lrg_render_list_set_keep (list, 30.0f);
	lrg_world3d_collect_render (world, LRG_CAMERA (camera), list);
	g_assert_cmpuint (lrg_render_list_get_total_items (list), ==, 2);
	n = lrg_render_list_get_n_items (list, LRG_RENDER_CATEGORY_OPAQUE) +
	    lrg_render_list_get_n_items (list, LRG_RENDER_CATEGORY_CUTOUT) +
	    lrg_render_list_get_n_items (list, LRG_RENDER_CATEGORY_TRANSPARENT);
	g_assert_cmpuint (n, ==, 1);
	_lrg_render_list_set_keep (list, 10.0f);
	lrg_world3d_collect_render (world, LRG_CAMERA (camera), list);
	g_assert_cmpuint (lrg_render_list_get_total_items (list), ==, 1);
	lrg_render_list_unref (list);
}

/* ==========================================================================
 * On the graphics card
 * ========================================================================== */

/* A chrome ball, boxes beside it, behind the camera and out of the picture. */
static LrgWorld3D *
ball_world (LrgEntity3D **out_behind)
{
	LrgWorld3D            *world = lrg_world3d_new ();
	g_autoptr(LrgMaterial) floor = paint (0.6f, 0.6f, 0.6f, 0.0f, 0.95f);
	g_autoptr(LrgMaterial) chrome = paint (0.95f, 0.95f, 0.95f, 1.0f, 0.02f);
	g_autoptr(LrgMaterial) red = paint (0.9f, 0.08f, 0.05f, 0.0f, 0.9f);
	g_autoptr(LrgMaterial) green = paint (0.1f, 0.8f, 0.12f, 0.0f, 0.9f);
	g_autoptr(LrgMaterial) blue = paint (0.1f, 0.2f, 0.9f, 0.0f, 0.9f);
	g_autoptr(LrgMaterial) yellow = paint (0.95f, 0.8f, 0.05f, 0.0f, 0.9f);
	LrgEntity3D           *e;

	add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, -0.5f, 0.0f, 40.0f, 1.0f, 40.0f, floor);
	add_shape (world, LRG_PRIMITIVE_UV_SPHERE, 0.0f, 1.0f, 0.0f, 2.0f, 2.0f, 2.0f, chrome);
	add_shape (world, LRG_PRIMITIVE_CUBE, -2.4f, 0.5f, 0.3f, 1.0f, 1.0f, 1.0f, red);
	add_shape (world, LRG_PRIMITIVE_CUBE, 2.4f, 0.75f, 0.0f, 1.0f, 1.5f, 1.0f, green);
	/* behind the camera, and beside it */
	e = add_shape (world, LRG_PRIMITIVE_CUBE, -2.0f, 1.5f, 9.0f, 3.0f, 3.0f, 1.0f, blue);
	add_shape (world, LRG_PRIMITIVE_CUBE, 3.5f, 1.5f, 7.0f, 2.0f, 3.0f, 1.0f, yellow);
	add_sun (world, 0.3f, -1.0f, -0.6f, 0.9f);
	add_sky (world, 0.5f);
	if (out_behind != NULL)
		*out_behind = e;
	return world;
}

static gint
blue_in (const Pic *p)
{
	gint i, n = 0;

	for (i = 0; i < p->w * p->h; i++)
		n += (gint) p->px[i * 4 + 2] > (gint) p->px[i * 4] * 3 / 2 + 10;
	return n;
}

static void
draw_a_box (LrgDepthPrepass *prepass,
            GrlShader       *shader,
            gpointer         user_data)
{
	(void) prepass;
	(void) shader;
	(void) user_data;
	DrawCube ((Vector3) { 0.0f, 0.0f, 0.0f }, 1.0f, 1.0f, 1.0f, WHITE);
}

/* The depth of the prepass gets into a scene image: from the second frame,
 * when both have the same format.  A blit, the only way of OpenGL ES, then
 * works between any two of them. */
static void
test_gpu_depth_copy (void)
{
	typedef void (*ReadPixelsFn) (gint x, gint y, gint w, gint h, guint format, guint type, gpointer pixels);
	ReadPixelsFn               read;
	g_autoptr(LrgDepthPrepass) prepass = NULL;
	g_autoptr(LrgCamera3D)     camera = NULL;
	RenderTexture2D            scene;
	gfloat                     depth = -1.0f, copied = -2.0f;
	guint                      fbo, tex, format, i;
	gboolean                   done = FALSE;

	NEED_GPU ();
	read = (ReadPixelsFn) rlGetProcAddress ("glReadPixels");
	g_assert_nonnull (read);
	prepass = lrg_depth_prepass_new (64, 64);
	camera = lrg_camera3d_new ();
	lrg_camera3d_set_position_xyz (camera, 0.0f, 0.0f, 3.0f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 0.0f, 0.0f);
	scene = LoadRenderTexture (64, 64);
	for (i = 0; i < 2; i++)
	{
		BeginTextureMode (scene);
		ClearBackground (BLACK);
		EndTextureMode ();
		g_assert_true (lrg_depth_prepass_record (prepass, LRG_CAMERA (camera), draw_a_box, NULL));
		done = _lrg_depth_prepass_copy_depth (prepass, scene.id, 64, 64);
	}
	g_assert_true (done);
	format = _lrg_depth_format_of (scene.id);
	g_assert_cmpuint (format, !=, 0);
	g_assert_cmpuint (_lrg_depth_prepass_get_format (prepass), ==, format);
	rlBindFramebuffer (RL_READ_FRAMEBUFFER, scene.id);
	read (32, 32, 1, 1, 0x1902, 0x1406, &depth);      /* GL_DEPTH_COMPONENT, GL_FLOAT */
	g_assert_cmpfloat (depth, >, 0.1f);
	g_assert_cmpfloat (depth, <, 0.9999f);

	/* and on into a texture, as the water does */
	fbo = rlLoadFramebuffer ();
	tex = _lrg_depth_texture_new (format, 64, 64);
	rlFramebufferAttach (fbo, tex, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
	g_assert_cmpuint (_lrg_depth_format_of (fbo), ==, format);
	g_assert_true (_lrg_depth_blit (scene.id, fbo, 64, 64));
	rlBindFramebuffer (RL_READ_FRAMEBUFFER, fbo);
	read (32, 32, 1, 1, 0x1902, 0x1406, &copied);
	g_assert_cmpfloat (copied, ==, depth);
	rlDisableFramebuffer ();
	rlUnloadFramebuffer (fbo);
	UnloadRenderTexture (scene);
	lrg_depth_prepass_release (prepass);
}

/* The mean colour of the first layer of textures. */
static void
first_layer (LrgRayScene *scene,
             guint8      *out)
{
	typedef void (*GetTexImageFn) (guint target, gint level, guint format, guint type, gpointer pixels);
	GetTexImageFn     get = (GetTexImageFn) rlGetProcAddress ("glGetTexImage");
	g_autofree guint8 *all = g_malloc0 (64 * 4);

	g_assert_nonnull (get);
	rlEnableShader (rlGetShaderIdDefault ());
	_lrg_ray_scene_bind (scene, rlGetShaderIdDefault (), 4);
	rlActiveTextureSlot (4 + LRG_RAY_SCENE_N_UNITS - 1);
	get (0x8C1A, 8, 0x1908, 0x1401, all);      /* 2D_ARRAY, the level of one texel, RGBA, UNSIGNED_BYTE */
	rlActiveTextureSlot (0);
	_lrg_ray_scene_unbind (scene, 4);
	rlDisableShader ();
	memcpy (out, all, 4);
}

static guint
plain_texture (guint8 r,
               guint8 g,
               guint8 b)
{
	guint8 px[4 * 4 * 4];
	guint  i;

	for (i = 0; i < 16; i++)
	{
		px[i * 4] = r;
		px[i * 4 + 1] = g;
		px[i * 4 + 2] = b;
		px[i * 4 + 3] = 255;
	}
	return rlLoadTexture (px, 4, 4, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
}

/* A new texture under the id of a deleted one shows in the next frame. */
static void
test_gpu_reused_texture (void)
{
	static const gfloat corners[9] = { -1.0f, 0.0f, -3.0f, 1.0f, 0.0f, -3.0f, 0.0f, 1.0f, -3.0f };
	static const gfloat uvs[6] = { 0.0f, 0.0f, 1.0f, 0.0f, 0.5f, 1.0f };
	static const gfloat here[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	LrgRayScene        *scene;
	LrgRayThing         thing;
	guint8              c[4];
	guint               red, green, i;

	NEED_GPU ();
	scene = _lrg_ray_scene_new ();
	if (_lrg_ray_scene_unsupported (scene) != NULL)
	{
		g_test_skip (_lrg_ray_scene_unsupported (scene));
		_lrg_ray_scene_free (scene);
		return;
	}
	red = plain_texture (255, 0, 0);
	memset (&thing, 0, sizeof thing);
	thing.shape_key = thing.thing_key = 1;
	thing.revision = 1;
	thing.shape.positions = corners;
	thing.shape.texcoords = uvs;
	thing.shape.n_vertices = 3;
	memcpy (thing.world, here, sizeof here);
	thing.material.color[0] = thing.material.color[1] = thing.material.color[2] = 1.0f;
	thing.material.roughness = 1.0f;
	thing.material.albedo = red;
	for (i = 0; i < 3; i++)
	{
		_lrg_ray_scene_begin (scene, eye, 100.0f, 1000, TRUE);
		(void) _lrg_ray_scene_add (scene, &thing);
		_lrg_ray_scene_end (scene);
		g_assert_true (_lrg_ray_scene_wait (scene, 30000));
	}
	first_layer (scene, c);
	g_assert_cmpuint (c[0], >, 250);
	g_assert_cmpuint (c[1], <, 5);

	rlUnloadTexture (red);
	green = plain_texture (0, 255, 0);
	if (green != red)
		g_test_skip ("this driver does not hand out the id again");
	else
	{
		_lrg_ray_scene_begin (scene, eye, 100.0f, 1000, FALSE);
		g_assert_true (_lrg_ray_scene_add (scene, &thing));
		_lrg_ray_scene_end (scene);
		first_layer (scene, c);
		g_assert_cmpuint (c[0], <, 5);
		g_assert_cmpuint (c[1], >, 250);
	}
	rlUnloadTexture (green);
	_lrg_ray_scene_release (scene, TRUE);
	_lrg_ray_scene_free (scene);
}

static void
test_gpu_ball (void)
{
	g_autoptr(LrgEntity3D)        none = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWorld3DRenderer) off = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	g_auto(Pic)                   b = { NULL, 0, 0 };
	g_auto(Pic)                   t = { NULL, 0, 0 };
	g_auto(Pic)                   kinds = { NULL, 0, 0 };
	LrgRaySceneStats              stats;
	LrgWorld3DView                view;
	gfloat                        c[3], ref[3], old[3], ours = 0.0f, before = 0.0f;
	gint                          x, y, n = 0;

	NEED_GPU ();
	world = ball_world (NULL);
	view_from (&view, lines (), 0.0f, 1.6f, 5.0f, 0.0f, 0.9f, 0.0f);
	r = renderer_with ("{level: photoreal, " PLAIN "}");
	off = renderer_with ("{level: photoreal, ray_tracing: false, " PLAIN "}");
	a = shoot (r, world, &view, 24, "ball-rays");
	b = shoot (off, world, &view, 24, "ball-screen");
	t = trace (world, &view, 0.5f, "ball-traced");
	g_assert_true (lrg_world3d_renderer_get_feature (r, LRG_RENDER_FEATURE_RAY_TRACING, NULL));
	g_assert_cmpuint (lrg_world3d_renderer_get_pass_count (r, LRG_WORLD3D_RENDER_PASS_RAYS), >, 0);
	g_assert_cmpuint (lrg_world3d_renderer_get_pass_count (off, LRG_WORLD3D_RENDER_PASS_RAYS), ==, 0);
	g_assert_true (_lrg_world3d_renderer_get_ray_stats (r, &stats));
	g_assert_cmpuint (stats.things, ==, 6);
	/* over the face of the ball */
	for (y = -6; y <= 6; y++)
		for (x = -6; x <= 6; x++)
		{
			gint px, py, k;

			if (x * x + y * y > 36)
				continue;
			project (&view, 0.13f * (gfloat) x, 1.0f + 0.13f * (gfloat) y, 0.0f, &px, &py);
			mean_at (&a, px, py, 1, c);
			mean_at (&b, px, py, 1, old);
			mean_at (&t, px, py, 1, ref);
			for (k = 0; k < 3; k++)
			{
				ours += fabsf (c[k] - ref[k]);
				before += fabsf (old[k] - ref[k]);
			}
			n += 3;
		}
	ours /= (gfloat) n;
	before /= (gfloat) n;
	g_test_message ("off the path traced ball by %.1f of 255, without rays by %.1f", (gdouble) ours, (gdouble) before);
	g_assert_cmpfloat (ours, <, 12.0f);
	g_assert_cmpfloat (ours, <, before * 0.6f);

	/* the box behind the camera, as large as it should be */
	x = blue_in (&a);
	y = blue_in (&t);
	g_test_message ("%d blue pixels, path traced %d, without rays %d", x, y, blue_in (&b));
	g_assert_cmpint (y, >, 10);
	g_assert_cmpint (x, >, y / 2);
	g_assert_cmpint (x, <, y * 3 / 2);
	g_assert_cmpint (blue_in (&b), ==, 0);

	/* a still has it too */
	{
		g_autoptr(GError)   error = NULL;
		g_autoptr(GrlImage) image = lrg_world3d_renderer_capture_still_view (r, world, &view, 4, 0, &error);
		gsize               size = 0;
		Pic                 still;

		g_assert_no_error (error);
		still.px = (guint8 *) grl_image_get_pixels (image, &size);
		still.w = a.w;
		still.h = a.h;
		g_assert_cmpuint (size, ==, (gsize) a.w * (gsize) a.h * 4);
		save (&still, "ball-still");
		g_test_message ("%d blue pixels in a still", blue_in (&still));
		g_assert_cmpint (blue_in (&still), >, y / 2);
	}

	/* and where it comes from: rays below the sky */
	lrg_world3d_renderer_set_render_mode (r, LRG_WORLD3D_RENDER_MODE_RAYS);
	kinds = shoot (r, world, &view, 2, "ball-kinds");
	n = 0;
	for (x = 0; x < kinds.w * kinds.h; x++)
		n += kinds.px[x * 4] > 60 && kinds.px[x * 4] > 2 * kinds.px[x * 4 + 2];
	g_assert_cmpint (n, >, kinds.w * kinds.h / 400);
	/* the floor does not mirror */
	project (&view, 0.0f, 0.0f, 2.0f, &x, &y);
	mean_at (&kinds, x, y, 1, c);
	g_assert_cmpfloat (c[0] + c[1] + c[2], <, 3.0f);
}

/* What moves behind the camera moves in the mirror, and leaves nothing. */
static void
test_gpu_moving (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWorld3DRenderer) fresh = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	g_auto(Pic)                   b = { NULL, 0, 0 };
	LrgEntity3D                  *box = NULL;
	LrgWorld3DView                view;
	gfloat                        sum = 0.0f;
	gint                          most = 0, off = 0, n = 0, i, x, y;

	NEED_GPU ();
	world = ball_world (&box);
	view_from (&view, lines (), 0.0f, 1.6f, 5.0f, 0.0f, 0.9f, 0.0f);
	r = renderer_with ("{level: photoreal, motion_blur: false, " PLAIN "}");
	fresh = renderer_with ("{level: photoreal, motion_blur: false, " PLAIN "}");
	for (i = 0; i < 24; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("moving-%02d", i);

		lrg_entity3d_set_position_xyz (box, -4.0f + 0.25f * (gfloat) i, 1.5f, 9.0f);
		pic_clear (&a);
		a = shoot (r, world, &view, 1, name);
	}
	b = shoot (fresh, world, &view, 16, "moving-still");
	/* over the ball */
	for (y = 0; y < a.h; y++)
		for (x = 0; x < a.w; x++)
		{
			gint cx, cy, rx, ry, k, d = 0;

			project (&view, 0.0f, 1.0f, 0.0f, &cx, &cy);
			project (&view, 0.85f, 1.0f, 0.0f, &rx, &ry);
			if ((x - cx) * (x - cx) + (y - cy) * (y - cy) > (rx - cx) * (rx - cx))
				continue;
			for (k = 0; k < 3; k++)
				d = MAX (d, ABS ((gint) a.px[(y * a.w + x) * 4 + k] - (gint) b.px[(y * a.w + x) * 4 + k]));
			sum += (gfloat) d;
			most = MAX (most, d);
			off += d > 40;
			n++;
		}
	sum /= (gfloat) n;
	g_test_message ("in motion and standing differ by %.2f, %d at most, %d of %d pixels by more than 40", (gdouble) sum, most, off, n);
	g_assert_cmpfloat (sum, <, 6.0f);
	g_assert_cmpint (off, <, n / 25);
}

/* A still thing seen by a still camera does not flicker. */
static void
test_gpu_still (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	LrgWorld3DView                view;
	gfloat                        worst = 0.0f;
	gint                          i;

	NEED_GPU ();
	world = ball_world (NULL);
	view_from (&view, lines (), 0.0f, 1.6f, 5.0f, 0.0f, 0.9f, 0.0f);
	r = renderer_with ("{level: photoreal, " PLAIN "}");
	a = shoot (r, world, &view, 40, NULL);
	for (i = 0; i < 6; i++)
	{
		g_auto(Pic) b = shoot (r, world, &view, 1, NULL);
		gsize       k, n = (gsize) a.w * (gsize) a.h * 4;
		gfloat      sum = 0.0f;

		for (k = 0; k < n; k++)
			sum += (gfloat) ABS ((gint) a.px[k] - (gint) b.px[k]);
		worst = MAX (worst, sum / (gfloat) n);
		memcpy (a.px, b.px, n);
	}
	g_test_message ("from frame to frame %.3f of 255", (gdouble) worst);
	g_assert_cmpfloat (worst, <, 0.6f);
}

/* A window pane in front of a wall shows the red box behind the camera. */
static void
test_gpu_window (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgMaterial)        wall = NULL;
	g_autoptr(LrgMaterial)        glass = NULL;
	g_autoptr(LrgMaterial)        red = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgWorld3DRenderer) off = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	g_auto(Pic)                   b = { NULL, 0, 0 };
	LrgWorld3DView                view;
	gfloat                        on[3], none[3];
	gint                          x, y;

	NEED_GPU ();
	wall = paint (0.05f, 0.05f, 0.05f, 0.0f, 1.0f);
	glass = paint (0.1f, 0.1f, 0.1f, 1.0f, 0.02f);
	lrg_material_set_base_color (glass, 0.9f, 0.9f, 0.9f, 0.6f);
	lrg_material_set_blend_mode (glass, LRG_MATERIAL_BLEND_ALPHA);
	red = lrg_material_new ();
	lrg_material_set_base_color (red, 0.9f, 0.02f, 0.02f, 1.0f);
	lrg_material_set_roughness (red, 0.9f);
	add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, 0.0f, -3.0f, 20.0f, 20.0f, 1.0f, wall);
	add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, 0.0f, 0.0f, 4.0f, 4.0f, 0.1f, glass);
	add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, 0.0f, 12.0f, 3.0f, 3.0f, 1.0f, red);
	add_sun (world, 0.0f, -0.3f, 1.0f, 1.0f);
	add_sky (world, 0.4f);
	view_from (&view, lines (), 0.0f, 0.0f, 6.0f, 0.0f, 0.0f, 0.0f);
	r = renderer_with ("{level: photoreal, " PLAIN "}");
	off = renderer_with ("{level: photoreal, ray_tracing: false, " PLAIN "}");
	a = shoot (r, world, &view, 12, "window-rays");
	b = shoot (off, world, &view, 12, "window-screen");
	x = a.w / 2;
	y = a.h / 2;
	mean_at (&a, x, y, 3, on);
	mean_at (&b, x, y, 3, none);
	g_test_message ("in the pane %.0f %.0f %.0f, without rays %.0f %.0f %.0f", (gdouble) on[0], (gdouble) on[1], (gdouble) on[2],
	                (gdouble) none[0], (gdouble) none[1], (gdouble) none[2]);
	g_assert_cmpfloat (on[0], >, on[1] * 1.8f);
	g_assert_cmpfloat (none[0], <, none[1] * 1.3f);

	/* and so does glass that light goes through, seen from its back, too */
	lrg_material_set_blend_mode (glass, LRG_MATERIAL_BLEND_OPAQUE);
	lrg_material_set_base_color (glass, 1.0f, 1.0f, 1.0f, 1.0f);
	lrg_material_set_metallic (glass, 0.0f);
	lrg_material_set_transmission (glass, 0.95f);
	lrg_material_set_thin_walled (glass, TRUE);
	{
		g_auto(Pic) c = shoot (r, world, &view, 12, "glass-rays");
		g_auto(Pic) d = shoot (off, world, &view, 12, "glass-screen");

		mean_at (&c, x, y, 3, on);
		mean_at (&d, x, y, 3, none);
		g_test_message ("in glass %.0f %.0f %.0f, without rays %.0f %.0f %.0f", (gdouble) on[0], (gdouble) on[1], (gdouble) on[2],
		                (gdouble) none[0], (gdouble) none[1], (gdouble) none[2]);
		g_assert_cmpfloat (on[0], >, on[1] * 1.15f);
		g_assert_cmpfloat (none[0], <, none[1] * 1.05f);
	}
}

/* Of a wood with more trees than rays are given, the near ones count. */
static void
one_plant (gconstpointer  mesh,
           guint          texture,
           const gfloat  *color,
           const gfloat  *world,
           gpointer       data)
{
	gfloat *far = (gfloat *) data;

	(void) mesh;
	(void) texture;
	(void) color;
	far[0] = MAX (far[0], sqrtf (world[12] * world[12] + world[14] * world[14]));
	far[1] += 1.0f;
}

static void
test_gpu_forest (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgCamera3D)        camera = lrg_camera3d_new ();
	g_autoptr(LrgFoliage)         plants = lrg_foliage_new ();
	g_autoptr(LrgFoliageLayer)    trees = lrg_foliage_layer_new ("trees", LRG_FOLIAGE_KIND_MESH);
	g_autoptr(LrgWorld3DRenderer) r = lrg_world3d_renderer_new ();
	LrgFoliageComponent          *forest;
	LrgRenderList                *list;
	LrgFoliageInstance            in;
	LrgEntity3D                  *entity;
	gfloat                        far[2] = { 0.0f, 0.0f };
	guint                         i, n, found = 0;
	gint                          x, z;

	NEED_GPU ();
	forest = lrg_foliage_component_new ();
	list = lrg_render_list_new ();
	lrg_foliage_set_grid (plants, 100, 100, 1.0f);
	lrg_foliage_layer_set_mesh (trees, "builtin:conifer");
	lrg_foliage_add_layer (plants, trees);
	memset (&in, 0, sizeof in);
	in.up[1] = 1.0f;
	in.scale = 1.0f;
	for (z = -50; z < 50; z++)
		for (x = -50; x < 50; x++)
		{
			in.position[0] = (gfloat) x + 50.5f;
			in.position[2] = (gfloat) z + 50.5f;
			g_assert_true (lrg_foliage_add_instance (plants, 0, &in));
		}
	lrg_foliage_component_set_foliage_set (forest, plants);
	entity = lrg_entity3d_new_with_name ("wood");
	lrg_entity3d_add_component (entity, LRG_COMPONENT (forest));
	lrg_entity3d_set_position_xyz (entity, -50.0f, 0.0f, -50.0f);
	lrg_world3d_add_entity (world, entity);
	g_object_unref (entity);
	lrg_camera3d_set_position_xyz (camera, 0.0f, 0.0f, 0.0f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 0.0f, -1.0f);
	lrg_world3d_collect_render (world, LRG_CAMERA (camera), list);
	n = lrg_render_list_get_total_items (list);
	for (i = 0; i < n; i++)
		found += _lrg_foliage_foreach_plant (_lrg_render_list_peek_item (list, i), r, 200.0f, 2048, one_plant, far);
	g_assert_cmpuint (found, ==, 1);
	g_test_message ("%.0f trees, the last %.1f away", (gdouble) far[1], (gdouble) far[0]);
	/* 2048 of them on a disc are 25.5 away at most */
	g_assert_cmpfloat (far[1], >, 1500.0f);
	g_assert_cmpfloat (far[1], <=, 2048.0f);
	g_assert_cmpfloat (far[0], <, 26.0f);
	g_object_unref (forest);
	lrg_render_list_unref (list);
}

/* A character posed by the graphics card, a tree, a furry ball and a thing
 * that swings, all behind the camera: the wall mirror has them. */
static void
test_gpu_gallery (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgMaterial)        mirror = NULL;
	g_autoptr(LrgWorld3DRenderer) r = NULL;
	g_autoptr(LrgSkinnedMesh)     skinned = NULL;
	g_autoptr(LrgFoliage)         plants = lrg_foliage_new ();
	g_autoptr(LrgFoliageLayer)    trees = lrg_foliage_layer_new ("trees", LRG_FOLIAGE_KIND_MESH);
	g_autoptr(LrgGroom)           groom = lrg_groom_new ("fur");
	g_autoptr(LrgGroomLayer)      hair = lrg_groom_layer_new ("fur", LRG_GROOM_KIND_HAIR);
	g_autoptr(LrgGroomCoat)       coat = NULL;
	g_autoptr(LrgMeshData)        ball_mesh = NULL;
	g_autoptr(GError)             error = NULL;
	g_auto(Pic)                   a = { NULL, 0, 0 };
	LrgSkinnedModelComponent     *character;
	LrgFoliageComponent          *forest;
	LrgMeshRendererComponent     *body;
	LrgGroomComponent            *fur;
	LrgFoliageInstance            in;
	LrgEntity3D                  *entity;
	LrgWorld3DView                view;
	const gfloat                  positions[12] = { -0.6f, 0.0f, 0.0f, 0.6f, 0.0f, 0.0f, 0.6f, 2.0f, 0.0f, -0.6f, 2.0f, 0.0f };
	const gfloat                  normals[12] = { 0, 0, -1, 0, 0, -1, 0, 0, -1, 0, 0, -1 };
	const guint8                  red[16] = { 255, 20, 20, 255, 255, 20, 20, 255, 255, 20, 20, 255, 255, 20, 20, 255 };
	const guint8                  bones[16] = { 0 };
	const guint32                 indices[6] = { 0, 2, 1, 0, 3, 2 };
	gfloat                        weights[16], pose[16], c[3];
	Soup                          soup;
	g_autofree guint32           *wide = NULL;
	gint                          i, x, y;

	NEED_GPU ();
	forest = lrg_foliage_component_new ();
	mirror = paint (0.95f, 0.95f, 0.95f, 1.0f, 0.02f);
	add_shape (world, LRG_PRIMITIVE_CUBE, 0.0f, 0.0f, -2.5f, 40.0f, 20.0f, 1.0f, mirror);
	add_sky (world, 0.7f);

	/* the character; its bone brings it from far away to x = -3 */
	memset (weights, 0, sizeof weights);
	for (i = 0; i < 4; i++)
		weights[i * 4] = 1.0f;
	skinned = lrg_skinned_mesh_new (1);
	g_assert_true (lrg_skinned_mesh_set_geometry (skinned, 4, positions, normals, NULL, red, bones, weights, 6, indices, &error));
	g_assert_no_error (error);
	character = g_object_new (LRG_TYPE_SKINNED_MODEL_COMPONENT, NULL);
	lrg_skinned_model_component_set_skinned_mesh (character, skinned);
	entity = lrg_entity3d_new_with_name ("Character");
	lrg_entity3d_add_component (entity, LRG_COMPONENT (character));
	lrg_entity3d_set_position_xyz (entity, 5.0f, 0.0f, 9.0f);
	lrg_world3d_add_entity (world, entity);
	g_object_unref (entity);

	/* the tree at x = 0 */
	lrg_foliage_set_grid (plants, 16, 16, 1.0f);
	lrg_foliage_layer_set_mesh (trees, "builtin:conifer");
	lrg_foliage_layer_set_size (trees, 2.0f, 3.0f);
	lrg_foliage_layer_set_color (trees, 0.3f, 1.0f, 0.3f, 1.0f);
	lrg_foliage_add_layer (plants, trees);
	memset (&in, 0, sizeof in);
	in.up[1] = 1.0f;
	in.scale = 1.0f;
	in.position[0] = 8.0f;
	in.position[2] = 8.0f;
	g_assert_true (lrg_foliage_add_instance (plants, 0, &in));
	lrg_foliage_component_set_foliage_set (forest, plants);
	entity = lrg_entity3d_new_with_name ("Forest");
	lrg_entity3d_add_component (entity, LRG_COMPONENT (forest));
	lrg_entity3d_set_position_xyz (entity, -8.0f, -0.2f, 1.0f);
	lrg_world3d_add_entity (world, entity);
	g_object_unref (entity);

	/* a grey ball in blue fur at x = 3 */
	soup = ball (24, 12, 0.0f);
	wide = g_new (guint32, soup.n_indices);
	for (i = 0; i < (gint) soup.n_indices; i++)
		wide[i] = soup.indices[i];
	ball_mesh = lrg_mesh_data_new_from_triangles (soup.positions, (gsize) soup.n_vertices * 3u, wide, soup.n_indices, &error);
	g_assert_no_error (error);
	lrg_mesh_data_compute_normals (ball_mesh, 180.0f);
	g_object_set (hair, "density", 40.0f, "length", 0.1f, "width", 0.05f, NULL);
	lrg_groom_layer_set_vector (hair, "root-color", 0.0f, 0.02f, 0.9f);
	lrg_groom_add_layer (groom, hair);
	coat = lrg_groom_grow (groom, ball_mesh, &error);
	g_assert_no_error (error);
	body = lrg_mesh_renderer_component_new_mesh_data (ball_mesh);
	fur = lrg_groom_component_new (coat);
	entity = lrg_entity3d_new_with_name ("Ball");
	lrg_entity3d_add_component (entity, LRG_COMPONENT (body));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (fur));
	lrg_entity3d_set_position_xyz (entity, 3.0f, 1.0f, 9.0f);
	lrg_world3d_add_entity (world, entity);
	g_object_unref (entity);
	soup_clear (&soup);

	view_from (&view, lines (), 0.0f, 1.0f, 6.0f, 0.0f, 1.0f, 0.0f);
	view.fovy = 35.0f;
	r = renderer_with ("{level: photoreal, " PLAIN "}");
	lrg_world3d_renderer_set_fallback_sun (r, FALSE);
	for (i = 0; i < 10; i++)
	{
		/* swinging in from the side */
		lrg_math3d_identity (pose);
		pose[12] = -8.0f - 0.3f * (gfloat) MAX (0, 6 - i);
		lrg_skinned_model_component_set_palette (character, pose, 1);
		pic_clear (&a);
		a = shoot (r, world, &view, 1, i == 9 ? "gallery" : NULL);
	}
	/* what stands at z = 9 appears at -13 behind the mirror at -2 */
	project (&view, -3.0f, 1.0f, -13.0f, &x, &y);
	mean_at (&a, x, y, 2, c);
	g_test_message ("character %.0f %.0f %.0f", (gdouble) c[0], (gdouble) c[1], (gdouble) c[2]);
	g_assert_cmpfloat (c[0], >, 2.0f * c[1]);
	project (&view, -5.0f, 1.0f, -13.0f, &x, &y);
	mean_at (&a, x, y, 2, c);
	g_assert_cmpfloat (c[0], <, 1.2f * c[1]);
	project (&view, 0.0f, 0.9f, -13.0f, &x, &y);
	mean_at (&a, x, y, 2, c);
	g_test_message ("tree %.0f %.0f %.0f", (gdouble) c[0], (gdouble) c[1], (gdouble) c[2]);
	g_assert_cmpfloat (c[1], >, 1.3f * c[0]);
	project (&view, 3.0f, 1.0f, -13.0f, &x, &y);
	mean_at (&a, x, y, 2, c);
	g_test_message ("fur %.0f %.0f %.0f", (gdouble) c[0], (gdouble) c[1], (gdouble) c[2]);
	g_assert_cmpfloat (c[2], >, 1.4f * c[0]);
	g_object_unref (character);
	g_object_unref (forest);
	g_object_unref (body);
	g_object_unref (fur);
}

/* ========================================================================== */

static gboolean
gpu_init (void)
{
	const gchar *display = g_getenv ("DISPLAY");

	/* Never on a live Wayland session: xrun.sh unsets WAYLAND_DISPLAY */
	if (display == NULL || *display == '\0' || g_getenv ("WAYLAND_DISPLAY") != NULL)
		return FALSE;
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (64, 64, "test-ray-tracing");
	return IsWindowReady ();
}

int
main (int   argc,
      char *argv[])
{
	int result;

	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ray-tracing/search", test_search);
	g_test_add_func ("/ray-tracing/changes", test_changes);
	g_test_add_func ("/ray-tracing/budget", test_budget);
	g_test_add_func ("/ray-tracing/exchange", test_exchange);
	g_test_add_func ("/ray-tracing/turns", test_turns);
	g_test_add_func ("/ray-tracing/quality", test_quality);
	g_test_add_func ("/ray-tracing/keep", test_keep);
	g_test_add_func ("/ray-tracing/gpu/depth-copy", test_gpu_depth_copy);
	g_test_add_func ("/ray-tracing/gpu/reused-texture", test_gpu_reused_texture);
	g_test_add_func ("/ray-tracing/gpu/ball", test_gpu_ball);
	g_test_add_func ("/ray-tracing/gpu/moving", test_gpu_moving);
	g_test_add_func ("/ray-tracing/gpu/still", test_gpu_still);
	g_test_add_func ("/ray-tracing/gpu/window", test_gpu_window);
	g_test_add_func ("/ray-tracing/gpu/gallery", test_gpu_gallery);
	g_test_add_func ("/ray-tracing/gpu/forest", test_gpu_forest);

	gpu_ready = gpu_init ();
	result = g_test_run ();
	if (gpu_ready)
		CloseWindow ();
	return result;
}
