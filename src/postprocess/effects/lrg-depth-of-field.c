/* lrg-depth-of-field.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"
#include "lrg-depth-of-field.h"
#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>
#include "core/lrg-prewarm.h"
#include "graphics/lrg-glsl-private.h"

/**
 * SECTION:lrg-depth-of-field
 * @Title: LrgDepthOfField
 * @Short_description: Depth of field for the HDR picture
 *
 * Every pixel has a signed blur radius from the thin lens equation
 * (lrg_depth_of_field_get_coc()): negative in front of the focus. The
 * picture is blurred in two layers, so neither bleeds where a lens would
 * not let it:
 *
 *  1. setup      half resolution colour and radius; of the four pixels
 *                under a texel only those near the closest one's radius
 *                count, so an edge does not mix both sides;
 *  2. tiles      the largest foreground radius of each tile, then of the
 *                tiles around it that can reach it: how far a blurred
 *                foreground spreads over what is behind it;
 *  3. background per pixel, the taps of its own radius that lie behind the
 *                focus and whose discs reach it. A sharp or blurred
 *                foreground is never sampled, so it has no glow around it.
 *                Pixels of the foreground get what is around them instead:
 *                the lens sees past the edge of a near object;
 *  4. foreground per pixel, the taps of the tile's radius that lie in front
 *                of the focus and whose discs reach it, each spreading its
 *                light over its own disc: colour and coverage;
 *  5. composite  full resolution: the sharp picture, the background by the
 *                pixel's own radius, then the foreground by its coverage.
 *
 * The taps lie on rings of the opening's shape, a texel apart
 * until the quality tier's most rings (3, 5, 8, 20).
 *
 * There is no CPU path: LrgPhotoDof has one for finished pictures, and the
 * path tracer has a real lens.
 */

#define DOF_TILE_MIN    (8)
#define DOF_TILE_REACH  (7)     /* tiles a foreground may spread over */

/* what the setup and the composite share: depth to signed radius.
 * lensA: projection m10, m14, 1 for orthographic, focus distance
 * lensB: blur per relative defocus (px), largest blur (px), sharp range */
#define DOF_LENS_GLSL \
    "uniform sampler2D depthMap;\n" \
    "uniform vec4 lensA;\n" \
    "uniform vec3 lensB;\n" \
    "float dof_radius(vec2 uv)\n" \
    "{\n" \
    "    float z = textureLod(depthMap, uv, 0.0).r * 2.0 - 1.0;\n" \
    "    float d = max(lensA.z > 0.5 ? (lensA.y - z) / lensA.x : lensA.y / (z + lensA.x), 0.0001);\n" \
    "    float off = d - lensA.w;\n" \
    "    off = sign(off) * max(abs(off) - lensB.z, 0.0);\n" \
    "    return clamp(lensB.x * off / d, -lensB.y, lensB.y);\n" \
    "}\n"

/* The colour is limited to what a half float holds: an infinite highlight
 * times a weight of 0 would be NaN all over its disc. */
static const gchar dof_setup_fs[] =
    LRG_GLSL_HEADER
    "in vec2 fragTexCoord;\n"
    "uniform sampler2D texture0;\n"
    "uniform vec2 texel;\n"      /* of the full picture */
    DOF_LENS_GLSL
    "out vec4 finalColor;\n"
    "void main()\n"
    "{\n"
    "    vec2 uv[4];\n"
    "    float r[4];\n"
    "    float near = 1e9;\n"
    "    uv[0] = fragTexCoord + vec2(-0.5, -0.5) * texel;\n"
    "    uv[1] = fragTexCoord + vec2(0.5, -0.5) * texel;\n"
    "    uv[2] = fragTexCoord + vec2(-0.5, 0.5) * texel;\n"
    "    uv[3] = fragTexCoord + vec2(0.5, 0.5) * texel;\n"
    "    for (int i = 0; i < 4; i++) {\n"
    "        r[i] = dof_radius(uv[i]);\n"
    "        near = min(near, r[i]);\n"
    "    }\n"
    "    vec3 c = vec3(0.0);\n"
    "    float sum = 0.0;\n"
    "    for (int i = 0; i < 4; i++) {\n"
    "        float w = max(1.0 - abs(r[i] - near) / max(0.5 * abs(near), 1.0), 0.0);\n"
    "        c += min(max(textureLod(texture0, uv[i], 0.0).rgb, vec3(0.0)), vec3(60000.0)) * w;\n"
    "        sum += w;\n"
    "    }\n"
    "    finalColor = vec4(c / max(sum, 0.0001), near);\n"
    "}\n";

/* the largest foreground radius under each tile, in half resolution texels */
static const gchar dof_tile_fs[] =
    LRG_GLSL_HEADER
    "in vec2 fragTexCoord;\n"
    "uniform sampler2D texture0;\n"
    "uniform vec2 texel;\n"      /* of the half resolution picture */
    "uniform float tile;\n"
    "out vec4 finalColor;\n"
    "void main()\n"
    "{\n"
    "    float m = 0.0;\n"
    "    int n = int(tile + 0.5);\n"
    "    vec2 base = fragTexCoord - 0.5 * (tile - 1.0) * texel;\n"
    "    for (int y = 0; y < n; y++)\n"
    "        for (int x = 0; x < n; x++)\n"
    "            m = max(m, -textureLod(texture0, base + vec2(float(x), float(y)) * texel, 0.0).a);\n"
    "    finalColor = vec4(m * 0.5, 0.0, 0.0, 1.0);\n"
    "}\n";

static const gchar dof_spread_fs[] =
    LRG_GLSL_HEADER
    "in vec2 fragTexCoord;\n"
    "uniform sampler2D texture0;\n"
    "uniform vec2 texel;\n"      /* of the tile picture */
    "uniform float tile;\n"
    "out vec4 finalColor;\n"
    "void main()\n"
    "{\n"
    "    float m = 0.0;\n"
    "    for (int y = -8; y <= 8; y++) {\n"
    "        for (int x = -8; x <= 8; x++) {\n"
    "            vec2 o = vec2(float(x), float(y));\n"
    "            float r = textureLod(texture0, fragTexCoord + o * texel, 0.0).r;\n"
    "            float gap = max(length(max(abs(o) - 1.0, vec2(0.0))) * tile, 0.0);\n"
    "            if (r >= gap) m = max(m, r);\n"
    "        }\n"
    "    }\n"
    "    finalColor = vec4(m, 0.0, 0.0, 1.0);\n"
    "}\n";

/* the rings of the opening: dof_ring_offset() is the unit offset of tap
 * @i of @n on a ring of radius @r (0 .. 1), pulled in to the polygon of
 * the blades, and in z the area the tap stands for (where the ring is
 * pulled in its taps lie closer); the distance that decides who reaches
 * whom stays @r, so both the blur and its highlights have the opening's
 * shape.
 * dof_spread() is how much more a tap of radius @own puts on each point
 * than one that fills the kernel; nothing is smaller than a texel.
 * shape: blades (0 round), rotation, curvature, most rings */
#define DOF_RINGS_GLSL \
    "uniform vec4 shape;\n" \
    "vec3 dof_ring_offset(int i, int n, float r)\n" \
    "{\n" \
    "    float a = (float(i) + 0.5 * fract(r * 7.31)) * 6.28318531 / float(n);\n" \
    "    float k = 1.0;\n" \
    "    if (shape.x > 2.5) {\n" \
    "        float s = 6.28318531 / shape.x;\n" \
    "        float d = mod(a - shape.y, s) - 0.5 * s;\n" \
    "        k = mix(cos(0.5 * s) / cos(d), 1.0, shape.z);\n" \
    "    }\n" \
    "    return vec3(vec2(cos(a), sin(a)) * (r * k), k * k);\n" \
    "}\n" \
    "float dof_spread(float kernel, float own)\n" \
    "{\n" \
    "    float k = max(kernel, 1.0) / max(own, 1.0);\n" \
    "    return k * k;\n" \
    "}\n" \
    "int dof_rings(float radius) { return int(clamp(ceil(radius), 1.0, shape.w)); }\n"

static const gchar dof_background_fs[] =
    LRG_GLSL_HEADER
    "in vec2 fragTexCoord;\n"
    "uniform sampler2D texture0;\n"
    "uniform vec2 texel;\n"      /* of the half resolution picture */
    DOF_RINGS_GLSL
    "out vec4 finalColor;\n"
    "void main()\n"
    "{\n"
    "    vec4 c = textureLod(texture0, fragTexCoord, 0.0);\n"
    "    float own = c.a * 0.5;\n"
    /* sharp: nothing to blur, and no part in the upsampling */
    "    if (abs(own) < 0.25) { finalColor = vec4(0.0); return; }\n"
    "    bool front = own < 0.0;\n"
    "    float radius = front ? 1.5 - own : own;\n"
    "    vec3 acc = front ? vec3(0.0) : c.rgb;\n"
    "    float sum = front ? 0.0 : 1.0;\n"
    "    vec3 over = vec3(0.0);\n"
    "    float overSum = 0.0;\n"
    "    float total = 1.0;\n"
    "    int rings = dof_rings(radius);\n"
    "    for (int j = 1; j <= rings; j++) {\n"
    "        float r = float(j) / float(rings);\n"
    "        int n = 6 * j;\n"
    "        for (int i = 0; i < n; i++) {\n"
    "            vec3 o = dof_ring_offset(i, n, r);\n"
    "            vec4 t = textureLod(texture0, fragTexCoord + o.xy * radius * texel, 0.0);\n"
    "            float far = t.a * 0.5;\n"
    "            total += o.z;\n"
    /* behind this foreground: anything well less near than it is */
    "            float w = front ? step(own * 0.6, far) : step(0.25, far) * clamp(far - r * radius + 0.5, 0.0, 1.0);\n"
    /* something less blurred lies in front of this point: it covers it by
     * what its smaller disc spreads here, the rest is the average */
    "            if (!front && far < 0.85 * own) {\n"
    "                w *= o.z * dof_spread(radius, far);\n"
    "                over += t.rgb * w;\n"
    "                overSum += w;\n"
    "            } else {\n"
    "                acc += t.rgb * (w * o.z);\n"
    "                sum += w * o.z;\n"
    "            }\n"
    "        }\n"
    "    }\n"
    "    if (sum + overSum <= 0.0) { finalColor = vec4(0.0); return; }\n"
    "    vec3 c1 = sum > 0.0 ? acc / sum : over / overSum;\n"
    "    if (overSum > 0.0) c1 = mix(c1, over / overSum, clamp(overSum / total, 0.0, 1.0));\n"
    "    finalColor = vec4(c1, 1.0);\n"
    "}\n";

static const gchar dof_foreground_fs[] =
    LRG_GLSL_HEADER
    "in vec2 fragTexCoord;\n"
    "uniform sampler2D texture0;\n"
    "uniform sampler2D tileMap;\n"
    "uniform vec2 texel;\n"      /* of the half resolution picture */
    DOF_RINGS_GLSL
    "out vec4 finalColor;\n"
    "void main()\n"
    "{\n"
    "    float radius = textureLod(tileMap, fragTexCoord, 0.0).r;\n"
    "    if (radius < 0.25) { finalColor = vec4(0.0); return; }\n"
    "    int rings = dof_rings(radius);\n"
    /* two depths: what is about as near as the nearest thing that reaches
     * this point, and what lies behind that */
    "    vec3 acc[2];\n"
    "    float sum[2];\n"
    "    float total = 0.0;\n"
    "    acc[0] = vec3(0.0); acc[1] = vec3(0.0);\n"
    "    sum[0] = 0.0; sum[1] = 0.0;\n"
    "    for (int j = 0; j <= rings; j++) {\n"
    "        float r = float(j) / float(rings);\n"
    "        int n = max(6 * j, 1);\n"
    "        for (int i = 0; i < n; i++) {\n"
    "            vec3 o = dof_ring_offset(i, n, r);\n"
    "            vec4 t = textureLod(texture0, fragTexCoord + o.xy * radius * texel, 0.0);\n"
    "            float near = -t.a * 0.5;\n"
    /* a tap spreads its light over its own disc, so it counts for as
     * many taps as that disc is smaller than this kernel */
    "            float w = step(0.25, near) * clamp(near - r * radius + 1.0, 0.0, 1.0);\n"
    "            w *= o.z * dof_spread(radius, near);\n"
    "            if (near >= 0.5 * radius) { acc[0] += t.rgb * w; sum[0] += w; }\n"
    "            else { acc[1] += t.rgb * w; sum[1] += w; }\n"
    "            total += o.z;\n"
    "        }\n"
    "    }\n"
    "    if (sum[0] + sum[1] <= 0.0) { finalColor = vec4(0.0); return; }\n"
    "    float cover = clamp((sum[0] + sum[1]) / total, 0.0, 1.0);\n"
    "    vec3 c = sum[1] > 0.0 ? acc[1] / sum[1] : acc[0] / sum[0];\n"
    "    if (sum[0] > 0.0) c = mix(c, acc[0] / sum[0], clamp(sum[0] / (total * cover), 0.0, 1.0));\n"
    "    finalColor = vec4(c * cover, cover);\n"
    "}\n";

static const gchar dof_composite_fs[] =
    LRG_GLSL_HEADER
    "in vec2 fragTexCoord;\n"
    "uniform sampler2D texture0;\n"
    "uniform sampler2D backMap;\n"
    "uniform sampler2D frontMap;\n"
    "uniform vec2 texel;\n"      /* of the half resolution picture */
    DOF_LENS_GLSL
    "out vec4 finalColor;\n"
    /* a layer through a small tent of @k texels: closes the gaps the rings
     * leave in small highlights (both layers are premultiplied) */
    "vec4 dof_fill(sampler2D map, float k)\n"
    "{\n"
    "    vec2 o = texel * k;\n"
    "    vec4 c = textureLod(map, fragTexCoord, 0.0) * 4.0;\n"
    "    c += (textureLod(map, fragTexCoord + vec2(o.x, 0.0), 0.0) + textureLod(map, fragTexCoord - vec2(o.x, 0.0), 0.0)\n"
    "        + textureLod(map, fragTexCoord + vec2(0.0, o.y), 0.0) + textureLod(map, fragTexCoord - vec2(0.0, o.y), 0.0)) * 2.0;\n"
    "    c += textureLod(map, fragTexCoord + o, 0.0) + textureLod(map, fragTexCoord - o, 0.0)\n"
    "        + textureLod(map, fragTexCoord + vec2(o.x, -o.y), 0.0) + textureLod(map, fragTexCoord + vec2(-o.x, o.y), 0.0);\n"
    "    return c / 16.0;\n"
    "}\n"
    "void main()\n"
    "{\n"
    "    vec4 sharp = textureLod(texture0, fragTexCoord, 0.0);\n"
    "    float r = dof_radius(fragTexCoord);\n"
    "    vec4 back = dof_fill(backMap, clamp(abs(r) * 0.25 - 0.5, 0.0, 1.2));\n"
    /* a sliver of background whose texels all went to a sharp foreground:
     * what is blurred a little further out */
    "    if (r > 0.5 && back.a < 0.05) {\n"
    "        for (int i = 0; i < 8; i++) {\n"
    "            float a = float(i) * 0.78539816;\n"
    "            back += textureLod(backMap, fragTexCoord + vec2(cos(a), sin(a)) * 2.0 * texel, 0.0);\n"
    "        }\n"
    "    }\n"
    "    vec4 front = dof_fill(frontMap, 0.8);\n"
    "    vec3 c = min(sharp.rgb, vec3(60000.0));\n"
    "    if (back.a > 0.001) c = mix(c, back.rgb / back.a, smoothstep(0.5, 1.5, abs(r)));\n"
    "    finalColor = vec4(c * (1.0 - front.a) + front.rgb, sharp.a);\n"
    "}\n";

enum
{
    DOF_SETUP,
    DOF_TILE,
    DOF_SPREAD,
    DOF_BACKGROUND,
    DOF_FOREGROUND,
    DOF_COMPOSITE,
    N_DOF_PASSES
};

struct _LrgDepthOfField
{
    LrgPostEffect   parent_instance;

    gfloat          focus_distance;
    gfloat          focus_range;
    gfloat          aperture;
    gfloat          sensor_height;    /* mm */
    gfloat          meters_per_unit;
    gfloat          strength;
    gfloat          max_blur;
    guint           blades;
    gfloat          blade_rotation;   /* degrees */
    gfloat          blade_curvature;

    /* the picture's depth, valid for the next apply */
    guint           depth_texture;
    gfloat          projection[16];
    guint           frame_height;

    GrlShader      *shaders[N_DOF_PASSES];
    gboolean        shaders_tried;
    gint            loc_texel[N_DOF_PASSES];
    gint            loc_tile[N_DOF_PASSES];
    gint            loc_shape[N_DOF_PASSES];
    gint            loc_lens_a[N_DOF_PASSES];
    gint            loc_lens_b[N_DOF_PASSES];
    gint            loc_depth[N_DOF_PASSES];
    gint            loc_tile_map;
    gint            loc_back_map;
    gint            loc_front_map;

    /* setup, background and foreground at half size; the two tile
     * pictures */
    RenderTexture2D half[3];
    RenderTexture2D tiles[2];
    guint           for_width;
    guint           for_height;
    guint           for_tile;
};

static void lrg_depth_of_field_prewarmable_init (LrgPrewarmableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgDepthOfField, lrg_depth_of_field, LRG_TYPE_POST_EFFECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_PREWARMABLE,
                                                      lrg_depth_of_field_prewarmable_init))

enum
{
    PROP_0,
    PROP_FOCUS_DISTANCE,
    PROP_FOCUS_RANGE,
    PROP_APERTURE,
    PROP_SENSOR_HEIGHT,
    PROP_METERS_PER_UNIT,
    PROP_STRENGTH,
    PROP_MAX_BLUR,
    PROP_BLADES,
    PROP_BLADE_ROTATION,
    PROP_BLADE_CURVATURE,
    N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * The lens
 * ========================================================================== */

/*
 * lens_scale:
 * The blur radius per relative defocus (d - focus) / d, in pixels of a
 * picture @image_height tall seen through a lens of @half_fov_tan (the
 * tangent of half the vertical field of view).
 */
static gfloat
lens_scale (LrgDepthOfField *self,
            gfloat           half_fov_tan,
            gint             image_height)
{
    gfloat sensor = self->sensor_height * 0.001f;
    gfloat f = 0.5f * sensor / MAX (half_fov_tan, 1e-4f);
    gfloat s = MAX (self->focus_distance * self->meters_per_unit, f * 1.01f);

    return 0.5f * (f / self->aperture) * (f / (s - f)) / sensor * (gfloat)image_height * self->strength;
}

static gfloat
largest_blur (LrgDepthOfField *self,
              gint             image_height)
{
    return self->max_blur * (gfloat)image_height / 1080.0f;
}

gfloat
lrg_depth_of_field_get_coc (LrgDepthOfField *self,
                            gfloat           distance,
                            gfloat           fov,
                            gint             image_height)
{
    gfloat most;
    gfloat off;
    gfloat r;

    g_return_val_if_fail (LRG_IS_DEPTH_OF_FIELD (self), 0.0f);
    g_return_val_if_fail (fov > 0.0f && fov < 180.0f, 0.0f);
    g_return_val_if_fail (image_height > 0, 0.0f);

    if (!(distance > 0.0001f))
        distance = 0.0001f;
    off = distance - self->focus_distance;
    off = off < 0.0f ? MIN (off + self->focus_range, 0.0f) : MAX (off - self->focus_range, 0.0f);
    r = lens_scale (self, tanf (fov * (gfloat)G_PI / 360.0f), image_height) * off / distance;
    most = largest_blur (self, image_height);
    return CLAMP (r, -most, most);
}

/* ==========================================================================
 * GPU
 * ========================================================================== */

static void
free_target (RenderTexture2D *rt)
{
    if (rt->id != 0 && IsWindowReady ())
        UnloadRenderTexture (*rt);
    memset (rt, 0, sizeof *rt);
}

static void
free_targets (LrgDepthOfField *self)
{
    guint i;

    for (i = 0; i < G_N_ELEMENTS (self->half); i++)
        free_target (&self->half[i]);
    for (i = 0; i < G_N_ELEMENTS (self->tiles); i++)
        free_target (&self->tiles[i]);
    self->for_width = 0;
    self->for_height = 0;
}

/* one half float target; the radius needs a sign, so RGBA8 will not do */
static gboolean
load_target (RenderTexture2D *rt,
             guint            w,
             guint            h,
             gint             filter)
{
    *rt = LoadRenderTextureEx ((gint)w, (gint)h, PIXELFORMAT_UNCOMPRESSED_R16G16B16A16);
    if (rt->id == 0 || rt->texture.id == 0 || !rlFramebufferComplete (rt->id))
    {
        free_target (rt);
        return FALSE;
    }
    SetTextureFilter (rt->texture, filter);
    SetTextureWrap (rt->texture, TEXTURE_WRAP_CLAMP);
    return TRUE;
}

/* (re)builds the targets for a @w x @h picture and @tile texels a tile.
 * Creating them binds framebuffers: the caller binds its own after. */
static gboolean
ensure_targets (LrgDepthOfField *self,
                guint            w,
                guint            h,
                guint            tile)
{
    guint hw = MAX ((w + 1) / 2, 1u);
    guint hh = MAX ((h + 1) / 2, 1u);
    gboolean ok;

    if (self->for_width == w && self->for_height == h && self->for_tile == tile)
        return self->half[0].id != 0;
    rlDrawRenderBatchActive ();
    free_targets (self);
    self->for_width = w;
    self->for_height = h;
    self->for_tile = tile;
    /* the gathers read exact texels, the composite blends between them */
    ok = load_target (&self->half[0], hw, hh, TEXTURE_FILTER_POINT) &&
         load_target (&self->half[1], hw, hh, TEXTURE_FILTER_BILINEAR) &&
         load_target (&self->half[2], hw, hh, TEXTURE_FILTER_BILINEAR) &&
         load_target (&self->tiles[0], (hw + tile - 1) / tile, (hh + tile - 1) / tile, TEXTURE_FILTER_POINT) &&
         load_target (&self->tiles[1], (hw + tile - 1) / tile, (hh + tile - 1) / tile, TEXTURE_FILTER_POINT);
    if (!ok)
    {
        guint i;

        g_warning ("depth of field: no half float render targets of %u x %u", w, h);
        for (i = 0; i < G_N_ELEMENTS (self->half); i++)
            free_target (&self->half[i]);
        for (i = 0; i < G_N_ELEMENTS (self->tiles); i++)
            free_target (&self->tiles[i]);
    }
    return ok;
}

static gboolean
ensure_shaders (LrgDepthOfField *self)
{
    static const gchar *sources[N_DOF_PASSES] = {
        dof_setup_fs, dof_tile_fs, dof_spread_fs, dof_background_fs, dof_foreground_fs, dof_composite_fs
    };
    gint i;

    if (self->shaders_tried || !IsWindowReady ())
        return self->shaders[DOF_COMPOSITE] != NULL;
    self->shaders_tried = TRUE;
    for (i = 0; i < N_DOF_PASSES; i++)
    {
        g_autoptr(GError) error = NULL;

        self->shaders[i] = lrg_post_effect_compile_shader (sources[i], &error);
        if (self->shaders[i] == NULL)
        {
            g_warning ("depth of field: pass %d: %s", i, error->message);
            for (i = 0; i < N_DOF_PASSES; i++)
                g_clear_object (&self->shaders[i]);
            return FALSE;
        }
        self->loc_texel[i] = grl_shader_get_location (self->shaders[i], "texel");
        self->loc_tile[i] = grl_shader_get_location (self->shaders[i], "tile");
        self->loc_shape[i] = grl_shader_get_location (self->shaders[i], "shape");
        self->loc_lens_a[i] = grl_shader_get_location (self->shaders[i], "lensA");
        self->loc_lens_b[i] = grl_shader_get_location (self->shaders[i], "lensB");
        self->loc_depth[i] = grl_shader_get_location (self->shaders[i], "depthMap");
    }
    self->loc_tile_map = grl_shader_get_location (self->shaders[DOF_FOREGROUND], "tileMap");
    self->loc_back_map = grl_shader_get_location (self->shaders[DOF_COMPOSITE], "backMap");
    self->loc_front_map = grl_shader_get_location (self->shaders[DOF_COMPOSITE], "frontMap");
    return TRUE;
}

/* a Texture2D for rlgl from an id */
static Texture2D
wrap_texture (guint id,
              guint w,
              guint h)
{
    Texture2D t;

    memset (&t, 0, sizeof t);
    t.id = id;
    t.width = (gint)w;
    t.height = (gint)h;
    t.mipmaps = 1;
    t.format = PIXELFORMAT_UNCOMPRESSED_R16G16B16A16;
    return t;
}

/* what one pass reads and writes besides its uniforms */
typedef struct
{
    guint            source;
    gfloat           texel[2];
    gfloat           tile;       /* texels a tile */
    RenderTexture2D *target;     /* NULL: the processor's */
    gint             extra_loc[2];
    Texture2D        extra[2];
    guint            n_extra;
} DofPass;

static void
run_pass (LrgDepthOfField *self,
          guint            which,
          const DofPass   *pass,
          const gfloat    *lens_a,
          const gfloat    *lens_b,
          guint            fbo,
          guint            width,
          guint            height)
{
    GrlShader *shader = self->shaders[which];
    Shader *handle = grl_shader_get_handle (shader);
    static const guint rings[] = { 3, 5, 8, 20 };
    gfloat shape[4];
    gfloat tile = pass->tile;
    guint i;

    if (pass->target != NULL)
    {
        fbo = pass->target->id;
        width = (guint)pass->target->texture.width;
        height = (guint)pass->target->texture.height;
    }
    lrg_post_effect_bind_framebuffer (fbo, width, height);
    shape[0] = (gfloat)self->blades;
    shape[1] = self->blade_rotation * (gfloat)G_PI / 180.0f;
    shape[2] = self->blade_curvature;
    shape[3] = (gfloat)rings[CLAMP ((gint)lrg_post_effect_get_quality_tier (LRG_POST_EFFECT (self)), 0, 3)];
    if (self->loc_texel[which] >= 0)
        SetShaderValue (*handle, self->loc_texel[which], pass->texel, SHADER_UNIFORM_VEC2);
    if (self->loc_tile[which] >= 0)
        SetShaderValue (*handle, self->loc_tile[which], &tile, SHADER_UNIFORM_FLOAT);
    if (self->loc_shape[which] >= 0)
        SetShaderValue (*handle, self->loc_shape[which], shape, SHADER_UNIFORM_VEC4);
    if (self->loc_lens_a[which] >= 0)
        SetShaderValue (*handle, self->loc_lens_a[which], lens_a, SHADER_UNIFORM_VEC4);
    if (self->loc_lens_b[which] >= 0)
        SetShaderValue (*handle, self->loc_lens_b[which], lens_b, SHADER_UNIFORM_VEC3);

    grl_shader_begin (shader);
    if (self->loc_depth[which] >= 0)
        SetShaderValueTexture (*handle, self->loc_depth[which],
                               wrap_texture (self->depth_texture, self->for_width, self->for_height));
    for (i = 0; i < pass->n_extra; i++)
        SetShaderValueTexture (*handle, pass->extra_loc[i], pass->extra[i]);
    lrg_post_effect_draw_fullscreen (pass->source, width, height);
    grl_shader_end (shader);
}

static void
lrg_depth_of_field_apply (LrgPostEffect *effect,
                          guint          source_texture_id,
                          guint          target_texture_id,
                          guint          width,
                          guint          height,
                          gfloat         delta_time)
{
    LrgDepthOfField *self = LRG_DEPTH_OF_FIELD (effect);
    gfloat k = lrg_post_effect_get_intensity (effect) * self->strength;
    gfloat lens_a[4];
    gfloat lens_b[3];
    guint frame_height;
    guint target_fbo;
    guint tile;
    guint hw;
    guint hh;
    DofPass p;

    (void)target_texture_id;
    (void)delta_time;

    /* nothing to go by, or nothing to do: the picture as it is.  A
     * parallel projection has no lens. */
    if (self->depth_texture == 0 || k <= 0.0f || self->projection[15] > 0.5f || !ensure_shaders (self))
    {
        lrg_post_effect_draw_fullscreen (source_texture_id, width, height);
        return;
    }

    frame_height = self->frame_height > 0 ? self->frame_height : height;
    lens_a[0] = self->projection[10];
    lens_a[1] = self->projection[14];
    lens_a[2] = 0.0f;
    lens_a[3] = self->focus_distance;
    lens_b[0] = lens_scale (self, 1.0f / MAX (fabsf (self->projection[5]), 1e-4f), (gint)frame_height) *
                lrg_post_effect_get_intensity (effect);
    lens_b[1] = largest_blur (self, (gint)frame_height);
    lens_b[2] = self->focus_range;

    rlDrawRenderBatchActive ();
    target_fbo = rlGetActiveFramebuffer ();
    tile = MAX ((guint)ceilf (lens_b[1] * 0.5f / (gfloat)DOF_TILE_REACH), (guint)DOF_TILE_MIN);
    if (!ensure_targets (self, width, height, tile))
    {
        lrg_post_effect_bind_framebuffer (target_fbo, width, height);
        lrg_post_effect_draw_fullscreen (source_texture_id, width, height);
        return;
    }
    hw = (guint)self->half[0].texture.width;
    hh = (guint)self->half[0].texture.height;

    /* 1. setup */
    memset (&p, 0, sizeof p);
    p.source = source_texture_id;
    p.texel[0] = 1.0f / (gfloat)width;
    p.texel[1] = 1.0f / (gfloat)height;
    p.target = &self->half[0];
    run_pass (self, DOF_SETUP, &p, lens_a, lens_b, 0, 0, 0);

    /* 2. the foreground's reach */
    p.source = self->half[0].texture.id;
    p.texel[0] = 1.0f / (gfloat)hw;
    p.texel[1] = 1.0f / (gfloat)hh;
    p.tile = (gfloat)tile;
    p.target = &self->tiles[0];
    run_pass (self, DOF_TILE, &p, lens_a, lens_b, 0, 0, 0);
    p.source = self->tiles[0].texture.id;
    p.texel[0] = 1.0f / (gfloat)self->tiles[0].texture.width;
    p.texel[1] = 1.0f / (gfloat)self->tiles[0].texture.height;
    /* the tiles are stretched over the picture: they lie a little closer
     * than their size when it is not a multiple of it */
    p.tile = MIN ((gfloat)hw * p.texel[0], (gfloat)hh * p.texel[1]);
    p.target = &self->tiles[1];
    run_pass (self, DOF_SPREAD, &p, lens_a, lens_b, 0, 0, 0);

    /* 3. background, 4. foreground */
    p.source = self->half[0].texture.id;
    p.texel[0] = 1.0f / (gfloat)hw;
    p.texel[1] = 1.0f / (gfloat)hh;
    p.target = &self->half[1];
    run_pass (self, DOF_BACKGROUND, &p, lens_a, lens_b, 0, 0, 0);
    p.target = &self->half[2];
    p.n_extra = 1;
    p.extra_loc[0] = self->loc_tile_map;
    p.extra[0] = self->tiles[1].texture;
    run_pass (self, DOF_FOREGROUND, &p, lens_a, lens_b, 0, 0, 0);

    /* 5. composite into the processor's target */
    p.source = source_texture_id;
    p.target = NULL;   /* the texel stays the half resolution's */
    p.n_extra = 2;
    p.extra_loc[0] = self->loc_back_map;
    p.extra[0] = self->half[1].texture;
    p.extra_loc[1] = self->loc_front_map;
    p.extra[1] = self->half[2].texture;
    run_pass (self, DOF_COMPOSITE, &p, lens_a, lens_b, target_fbo, width, height);
}

static void
lrg_depth_of_field_set_scene_depth (LrgPostEffect *effect,
                                    guint          depth_texture_id,
                                    const gfloat  *projection,
                                    guint          frame_height)
{
    LrgDepthOfField *self = LRG_DEPTH_OF_FIELD (effect);

    self->depth_texture = projection != NULL ? depth_texture_id : 0;
    if (projection != NULL)
        memcpy (self->projection, projection, sizeof self->projection);
    self->frame_height = frame_height;
}

static gboolean
lrg_depth_of_field_initialize (LrgPostEffect  *effect,
                               guint           width,
                               guint           height,
                               GError        **error)
{
    /* GPU resources are built lazily on the first apply */
    (void)effect;
    (void)width;
    (void)height;
    (void)error;
    return TRUE;
}

static void
lrg_depth_of_field_shutdown (LrgPostEffect *effect)
{
    LrgDepthOfField *self = LRG_DEPTH_OF_FIELD (effect);
    guint i;

    free_targets (self);
    for (i = 0; i < N_DOF_PASSES; i++)
        g_clear_object (&self->shaders[i]);
    self->shaders_tried = FALSE;
    self->depth_texture = 0;
}

static const gchar *
lrg_depth_of_field_get_name (LrgPostEffect *effect)
{
    (void)effect;
    return "depth-of-field";
}

/* compiles the pass shaders ahead of the first frame */
static gboolean
lrg_depth_of_field_prewarm (LrgPrewarmable *prewarmable)
{
    ensure_shaders (LRG_DEPTH_OF_FIELD (prewarmable));
    return TRUE;
}

static void
lrg_depth_of_field_prewarmable_init (LrgPrewarmableInterface *iface)
{
    iface->prewarm = lrg_depth_of_field_prewarm;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

#define FLOAT_ACCESSORS(name, field, lo, hi, prop) \
gfloat \
lrg_depth_of_field_get_##name (LrgDepthOfField *self) \
{ \
    g_return_val_if_fail (LRG_IS_DEPTH_OF_FIELD (self), 0.0f); \
    return self->field; \
} \
\
void \
lrg_depth_of_field_set_##name (LrgDepthOfField *self, \
                               gfloat           value) \
{ \
    g_return_if_fail (LRG_IS_DEPTH_OF_FIELD (self)); \
    if (!isfinite (value)) \
        return; \
    value = CLAMP (value, lo, hi); \
    if (self->field == value) \
        return; \
    self->field = value; \
    g_object_notify_by_pspec (G_OBJECT (self), properties[prop]); \
}

FLOAT_ACCESSORS (focus_distance, focus_distance, 0.001f, 1000000.0f, PROP_FOCUS_DISTANCE)
FLOAT_ACCESSORS (focus_range, focus_range, 0.0f, 1000000.0f, PROP_FOCUS_RANGE)
FLOAT_ACCESSORS (aperture, aperture, 0.5f, 64.0f, PROP_APERTURE)
FLOAT_ACCESSORS (sensor_height, sensor_height, 1.0f, 200.0f, PROP_SENSOR_HEIGHT)
FLOAT_ACCESSORS (meters_per_unit, meters_per_unit, 0.0001f, 10000.0f, PROP_METERS_PER_UNIT)
FLOAT_ACCESSORS (strength, strength, 0.0f, 100.0f, PROP_STRENGTH)
FLOAT_ACCESSORS (max_blur, max_blur, 1.0f, 128.0f, PROP_MAX_BLUR)

void
lrg_depth_of_field_get_blades (LrgDepthOfField *self,
                               guint           *blades,
                               gfloat          *rotation,
                               gfloat          *curvature)
{
    g_return_if_fail (LRG_IS_DEPTH_OF_FIELD (self));

    if (blades != NULL)
        *blades = self->blades;
    if (rotation != NULL)
        *rotation = self->blade_rotation;
    if (curvature != NULL)
        *curvature = self->blade_curvature;
}

void
lrg_depth_of_field_set_blades (LrgDepthOfField *self,
                               guint            blades,
                               gfloat           rotation,
                               gfloat           curvature)
{
    g_return_if_fail (LRG_IS_DEPTH_OF_FIELD (self));

    blades = blades < 3 ? 0 : MIN (blades, 16u);
    rotation = isfinite (rotation) ? CLAMP (rotation, -360.0f, 360.0f) : 0.0f;
    curvature = isfinite (curvature) ? CLAMP (curvature, 0.0f, 1.0f) : 0.0f;
    if (self->blades != blades)
    {
        self->blades = blades;
        g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_BLADES]);
    }
    if (self->blade_rotation != rotation)
    {
        self->blade_rotation = rotation;
        g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_BLADE_ROTATION]);
    }
    if (self->blade_curvature != curvature)
    {
        self->blade_curvature = curvature;
        g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_BLADE_CURVATURE]);
    }
}

static void
lrg_depth_of_field_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
    LrgDepthOfField *self = LRG_DEPTH_OF_FIELD (object);

    switch (prop_id)
    {
    case PROP_FOCUS_DISTANCE:  g_value_set_float (value, self->focus_distance); break;
    case PROP_FOCUS_RANGE:     g_value_set_float (value, self->focus_range); break;
    case PROP_APERTURE:        g_value_set_float (value, self->aperture); break;
    case PROP_SENSOR_HEIGHT:   g_value_set_float (value, self->sensor_height); break;
    case PROP_METERS_PER_UNIT: g_value_set_float (value, self->meters_per_unit); break;
    case PROP_STRENGTH:        g_value_set_float (value, self->strength); break;
    case PROP_MAX_BLUR:        g_value_set_float (value, self->max_blur); break;
    case PROP_BLADES:          g_value_set_uint (value, self->blades); break;
    case PROP_BLADE_ROTATION:  g_value_set_float (value, self->blade_rotation); break;
    case PROP_BLADE_CURVATURE: g_value_set_float (value, self->blade_curvature); break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
lrg_depth_of_field_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
    LrgDepthOfField *self = LRG_DEPTH_OF_FIELD (object);

    switch (prop_id)
    {
    case PROP_FOCUS_DISTANCE:
        lrg_depth_of_field_set_focus_distance (self, g_value_get_float (value));
        break;
    case PROP_FOCUS_RANGE:
        lrg_depth_of_field_set_focus_range (self, g_value_get_float (value));
        break;
    case PROP_APERTURE:
        lrg_depth_of_field_set_aperture (self, g_value_get_float (value));
        break;
    case PROP_SENSOR_HEIGHT:
        lrg_depth_of_field_set_sensor_height (self, g_value_get_float (value));
        break;
    case PROP_METERS_PER_UNIT:
        lrg_depth_of_field_set_meters_per_unit (self, g_value_get_float (value));
        break;
    case PROP_STRENGTH:
        lrg_depth_of_field_set_strength (self, g_value_get_float (value));
        break;
    case PROP_MAX_BLUR:
        lrg_depth_of_field_set_max_blur (self, g_value_get_float (value));
        break;
    case PROP_BLADES:
        lrg_depth_of_field_set_blades (self, g_value_get_uint (value), self->blade_rotation, self->blade_curvature);
        break;
    case PROP_BLADE_ROTATION:
        lrg_depth_of_field_set_blades (self, self->blades, g_value_get_float (value), self->blade_curvature);
        break;
    case PROP_BLADE_CURVATURE:
        lrg_depth_of_field_set_blades (self, self->blades, self->blade_rotation, g_value_get_float (value));
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
lrg_depth_of_field_class_init (LrgDepthOfFieldClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);
    LrgPostEffectClass *effect_class = LRG_POST_EFFECT_CLASS (klass);
    const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

    object_class->get_property = lrg_depth_of_field_get_property;
    object_class->set_property = lrg_depth_of_field_set_property;

    effect_class->initialize = lrg_depth_of_field_initialize;
    effect_class->shutdown = lrg_depth_of_field_shutdown;
    effect_class->apply = lrg_depth_of_field_apply;
    effect_class->get_name = lrg_depth_of_field_get_name;
    effect_class->set_scene_depth = lrg_depth_of_field_set_scene_depth;

    /**
     * LrgDepthOfField:focus-distance:
     *
     * The sharp distance along the view axis, in world units.
     *
     * Since: 0.34
     */
    properties[PROP_FOCUS_DISTANCE] =
        g_param_spec_float ("focus-distance", "Focus Distance", "Sharp distance in world units",
                            0.001f, 1000000.0f, 10.0f, rw);

    /**
     * LrgDepthOfField:focus-range:
     *
     * How far around the focus distance everything is kept perfectly
     * sharp, in world units (0: a real lens).
     *
     * Since: 0.34
     */
    properties[PROP_FOCUS_RANGE] =
        g_param_spec_float ("focus-range", "Focus Range", "Extra sharp depth in world units",
                            0.0f, 1000000.0f, 0.0f, rw);

    /**
     * LrgDepthOfField:aperture:
     *
     * The f-number.
     *
     * Since: 0.34
     */
    properties[PROP_APERTURE] =
        g_param_spec_float ("aperture", "Aperture", "f-number: small blurs more", 0.5f, 64.0f, 2.8f, rw);

    /**
     * LrgDepthOfField:sensor-height:
     *
     * The sensor's height in millimetres.
     *
     * Since: 0.34
     */
    properties[PROP_SENSOR_HEIGHT] =
        g_param_spec_float ("sensor-height", "Sensor Height", "Sensor height in millimetres",
                            1.0f, 200.0f, 24.0f, rw);

    /**
     * LrgDepthOfField:meters-per-unit:
     *
     * Metres per world unit.
     *
     * Since: 0.34
     */
    properties[PROP_METERS_PER_UNIT] =
        g_param_spec_float ("meters-per-unit", "Meters Per Unit", "Metres per world unit",
                            0.0001f, 10000.0f, 1.0f, rw);

    /**
     * LrgDepthOfField:strength:
     *
     * The factor on the physical blur.
     *
     * Since: 0.34
     */
    properties[PROP_STRENGTH] =
        g_param_spec_float ("strength", "Strength", "Factor on the physical blur", 0.0f, 100.0f, 1.0f, rw);

    /**
     * LrgDepthOfField:max-blur:
     *
     * The largest blur radius, in pixels of a 1080 pixel tall picture.
     *
     * Since: 0.34
     */
    properties[PROP_MAX_BLUR] =
        g_param_spec_float ("max-blur", "Max Blur", "Largest blur radius in pixels at 1080p",
                            1.0f, 128.0f, 32.0f, rw);

    /**
     * LrgDepthOfField:blades:
     *
     * The number of aperture blades, 0 for a round opening.
     *
     * Since: 0.34
     */
    properties[PROP_BLADES] =
        g_param_spec_uint ("blades", "Blades", "Aperture blades, 0 for round", 0, 16, 0, rw);

    /**
     * LrgDepthOfField:blade-rotation:
     *
     * The turn of the opening in degrees.
     *
     * Since: 0.34
     */
    properties[PROP_BLADE_ROTATION] =
        g_param_spec_float ("blade-rotation", "Blade Rotation", "Turn of the opening in degrees",
                            -360.0f, 360.0f, 0.0f, rw);

    /**
     * LrgDepthOfField:blade-curvature:
     *
     * 0 for straight blades .. 1 for a circle.
     *
     * Since: 0.34
     */
    properties[PROP_BLADE_CURVATURE] =
        g_param_spec_float ("blade-curvature", "Blade Curvature", "Straight blades (0) to a circle (1)",
                            0.0f, 1.0f, 0.0f, rw);

    g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_depth_of_field_init (LrgDepthOfField *self)
{
    self->focus_distance = 10.0f;
    self->aperture = 2.8f;
    self->sensor_height = 24.0f;
    self->meters_per_unit = 1.0f;
    self->strength = 1.0f;
    self->max_blur = 32.0f;
    lrg_post_effect_set_priority (LRG_POST_EFFECT (self), LRG_DEPTH_OF_FIELD_PRIORITY);

    /* compile ahead of the first frame when a loading screen prewarms */
    lrg_prewarm_track (LRG_PREWARMABLE (self));
}

LrgDepthOfField *
lrg_depth_of_field_new (void)
{
    return g_object_new (LRG_TYPE_DEPTH_OF_FIELD, NULL);
}
