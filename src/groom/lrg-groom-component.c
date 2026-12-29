/* lrg-groom-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGroomComponent implementation.  A coat at rest is drawn as ordinary
 * models with ordinary materials.  One that sways is drawn with the light
 * set's own lighting behind a vertex stage that bends the strands; shadow
 * passes and debug views use the pass's shader and see it unbent.
 *
 * Cards are always drawn here, with blending off: cut out texels at the
 * edges of a barb are half transparent, and mixed with whatever was drawn
 * before them they would show the background through the feathers behind.
 */

#include "lrg-groom-private.h"
#include "lrg-groom-live-private.h"
#include "../air/lrg-air-flow-component.h"
#include "../lighting/lrg-shadow-renderer.h"
#include "../substance/lrg-substance-parts.h"
#include "../substance/lrg-coat-private.h"
#include "lrg-groom-component.h"
#include "../substance/lrg-condition-look-private.h"
#include "lrg-groom-component-private.h"
#include "lrg-groom-motion-private.h"
#include "lrg-groom-near-private.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-draw-cull-private.h"
#include "../graphics/lrg-shader-asset.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "../world3d/lrg-item-shader-private.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-mesh-renderer-component-private.h"
#include "lrg-groom.h"
#include <raylib.h>
#include <rlgl.h>
#include "../graphics/lrg-gpu-thread-private.h"

#define N_DETAILS (3)

/* raylib's MAX_MATERIAL_MAPS (its config.h is private) */
#define RAYLIB_MATERIAL_MAPS (12)

struct _LrgGroomComponent
{
	LrgComponent    parent_instance;

	LrgGroomCoat   *coat;
	gchar          *groom;            /* file to grow the coat from */
	gboolean        tint_skin;
	gboolean        grown;            /* or tried */
	gboolean        from_file;        /* the coat was grown from that file */
	guint64         tinted;           /* serial of the mesh it coloured, or 0 */
	gfloat         *skin_colors;      /* of that mesh before; NULL: it had none */
	gint            best;             /* LrgGroomDetail */
	gfloat          card_distance;
	gfloat          simple_distance;
	gfloat          gusts;
	gfloat          motion;
	gboolean        cast_shadows;
	LrgGroomDetail  shadow_detail;
	gfloat          thin_distance;
	gint            layer;

	gfloat          wind[3];
	gfloat          sway[3];
	gfloat          speed[3];         /* of the sway */
	gfloat          last[3];          /* where the entity was */
	gboolean        has_last;
	gfloat          time;

	/* per detail, then per layer of the coat */
	GPtrArray      *models[N_DETAILS];
	GPtrArray      *materials[N_DETAILS];
	GPtrArray      *drawn[N_DETAILS];     /* what the two above belong to */
	LrgBoundingBox3D bounds[N_DETAILS];
	gfloat          reach[N_DETAILS]; /* how far wind may move a vertex */
	guint           triangles[N_DETAILS];
	GPtrArray      *own_materials;    /* LrgMaterial or NULL per layer */

	LrgShaderAsset *shader;
	gboolean        shader_tried;

	/* a coat that changes while it is drawn: NULL for one that does not */
	LrgCoatWater   *water;
	gboolean        patched;
	GPtrArray      *live[N_DETAILS];      /* GroomLive or NULL per layer */
	LrgShaderAsset *wet_shader;
	gboolean        wet_shader_tried;
	gsize           sent;

	/* the skin where water lies on it, between the locks */
	gboolean        bends;            /* somebody says how its joints stand */
	LrgMeshData    *scalp;            /* what of it is near hair, NULL until it is asked for */
	struct _Damp   *damps;            /* by spot of the water */
	ConditionSkin  *damp;

	/* hair that swings */
	LrgGroomMotion *swing;
	LrgEntity3D    *whose;            /* it belongs to, when not the one it is on; weak */
	gboolean        own_motion;       /* made here, for the part "strands" */
	gboolean        motion_failed;
	guint           guides;
	gchar          *motion_material;
	gchar          *motion_layer;
	gfloat          motion_distance;
	gfloat          away;             /* of the eye, in the last picture */
	gboolean        was_drawn;        /* ever */
	guint           shown_solid;      /* which fields of the motion the textures have */
	guint           unseen;           /* steps since it was */
	gfloat          moves;            /* how much of the motion there is, 0 .. 1 */
	guint           asked;            /* generation of the parts */
	gboolean        swings;           /* the part is on */
	gboolean        is_far;
	guint           thin;             /* one guide in this many is worked out */
	guint64         without;          /* layers that are left out, as bits */
	GrlTexture     *shifts;
	GrlTexture     *field;
	GrlTexture     *worn;
	guint           shown_stamp;
	LrgShaderAsset *cast_shader;
	gboolean        cast_shader_tried;
};

static gboolean
is_live (LrgGroomComponent *self)
{
	return self->water != NULL || self->patched || self->swing != NULL;
}

static gboolean
is_moving (LrgGroomComponent *self,
           guint              layer)
{
	return self->swing != NULL && self->moves > 0.0f && _lrg_groom_motion_get_layer (self->swing) == layer;
}

G_DEFINE_FINAL_TYPE (LrgGroomComponent, lrg_groom_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_COAT,
	PROP_BEST_DETAIL,
	PROP_CARD_DISTANCE,
	PROP_SIMPLE_DISTANCE,
	PROP_GUSTS,
	PROP_MOTION_RESPONSE,
	PROP_CAST_SHADOWS,
	PROP_SHADOW_DETAIL,
	PROP_THIN_DISTANCE,
	PROP_LAYER,
	PROP_GROOM_PATH,
	PROP_TINT_SKIN,
	PROP_GUIDES,
	PROP_MOTION_MATERIAL,
	PROP_MOTION_LAYER,
	PROP_MOTION_DISTANCE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* both waves of a gust, 2.1 and 5.3 a second, are back where they began */
#define GUST_PERIOD (62.8318531f)

/* keep in step with lrg_groom_sway_mesh() */
static const gchar sway_vertex[] =
	"out vec2 fragTexCoord2;\n"
	"void main() {\n"
	"    vec3 p = vertexPosition;\n"
	"    float phase = vertexTexCoord2.y * 6.2831853;\n"
	"    float g = 1.0 + groomGusts * (0.6 * sin(lrgTime * 2.1 + phase * 0.35 + p.x * 1.7 + p.z * 1.3) +\n"
	"                                  0.4 * sin(lrgTime * 5.3 + phase));\n"
	"    vec3 w = groomWind * g;\n"
	"    p += w * vertexTexCoord2.x / sqrt(1.0 + dot(w, w));\n"
	"    fragPosition = vec3(matModel * vec4(p, 1.0));\n"
	"    fragTexCoord = vertexTexCoord;\n"
	"    fragTexCoord2 = vec2(0.0);\n"
	"    fragColor = vertexColor;\n"
	"    fragNormal = vec3(matNormal * vec4(vertexNormal, 0.0));\n"
	"    gl_Position = mvp * vec4(p, 1.0);\n"
	"}\n";

/* The strands that follow guides: carry_place () in lrg-groom-motion.c has the same, keep them
 * in step.  The four guides of a vertex come where a body has its bones. */
#define MOTION_GLSL \
	"vec4 groomNode(int row, int at, float q, int g) {\n" \
	"    int y = row * int(groomGuides + 0.5) + g;\n" \
	"    return mix(texelFetch(groomShifts, ivec2(at, y), 0), texelFetch(groomShifts, ivec2(at + 1, y), 0), q);\n" \
	"}\n" \
	"vec4 groomField(sampler2D of, vec3 p) {\n" \
	"    vec3 q = (p - groomFieldLow) / groomFieldCell;\n" \
	"    if (any(lessThan(q, vec3(0.0))) || any(greaterThanEqual(q, groomFieldSize - 1.0))) return vec4(0.0, 0.0, 0.0, 1.0);\n" \
	"    ivec3 i = ivec3(q);\n" \
	"    vec3 t = q - vec3(i);\n" \
	"    int ny = int(groomFieldSize.y);\n" \
	"    vec4 s = vec4(0.0);\n" \
	"    for (int c = 0; c < 8; c++) {\n" \
	"        ivec3 o = ivec3(c & 1, (c >> 1) & 1, c >> 2);\n" \
	"        vec3 w = mix(1.0 - t, t, vec3(o));\n" \
	"        s += w.x * w.y * w.z * texelFetch(of, ivec2(i.x + o.x, (i.z + o.z) * ny + i.y + o.y), 0);\n" \
	"    }\n" \
	"    return s;\n" \
	"}\n" \
	"void groomMove(inout vec3 p, inout vec3 n) {\n" \
	"    vec3 was = p, d = vec3(0.0), rest = vec3(0.0);\n" \
	"    vec4 turn = vec4(0.0);\n" \
	"    float f = clamp(vertexTexCoord.x, 0.0, 1.0) * (groomNodes - 1.0);\n" \
	"    int at = int(min(f, groomNodes - 2.0));\n" \
	"    float q = f - float(at);\n" \
	"    vec3 went[4], here[4];\n" \
	"    float w[4], sum = 0.0;\n" \
	"    for (int k = 0; k < 4; k++) {\n" \
	"        int g = int(vertexBoneIndices[k] + 0.5);\n" \
	"        went[k] = groomNode(0, at, q, g).xyz;\n" \
	"        here[k] = groomNode(2, at, q, g).xyz;\n" \
	"        w[k] = vertexBoneWeights[k] * (1.0 - smoothstep(0.08, 0.20, length(went[k] - went[0])));\n" \
	"        sum += w[k];\n" \
	"    }\n" \
	"    for (int k = 0; k < 4; k++) {\n" \
	"        w[k] /= max(sum, 1e-6);\n" \
	"        d += w[k] * went[k];\n" \
	"        rest += w[k] * here[k];\n" \
	"        turn += w[k] * groomNode(1, at, q, int(vertexBoneIndices[k] + 0.5));\n" \
	"    }\n" \
	"    turn /= max(length(turn), 1e-6);\n" \
	"    turn.xyz *= groomMotion;\n" \
	"    vec3 off = p - rest, faced = n;\n" \
	"    p += 2.0 * cross(turn.xyz, cross(turn.xyz, off) + off * turn.w) + d * groomMotion;\n" \
	"    n += 2.0 * cross(turn.xyz, cross(turn.xyz, n) + n * turn.w);\n" \
	"    if (groomTouches > 0.5 && vertexTexCoord.x > 0.0) {\n" \
	"        float grows = min(vertexTexCoord.x / 0.12, 1.0) * groomMotion;\n" \
	"        for (int s = 0; s < 2; s++)\n" \
	"            for (int k = 0; k < 4; k++) {\n" \
	"                float counts = grows * (1.0 - smoothstep(0.05, 0.09, length(p - here[k] - went[k])));\n" \
	"                if (w[k] <= 0.02 || counts <= 0.0) continue;\n" \
	"                int y = (3 + s) * int(groomGuides + 0.5) + int(vertexBoneIndices[k] + 0.5);\n" \
	"                for (int c = 0; c < 2; c++) {\n" \
	"                    vec4 ball = texelFetch(groomShifts, ivec2(at + c, y), 0);\n" \
	"                    vec3 way = p - ball.xyz;\n" \
	"                    float far = length(way), deep = ball.w + 0.003 - far;\n" \
	"                    if (ball.w > 0.0 && deep > 0.0 && far > 1e-6) p += way * (counts * deep / far);\n" \
	"                }\n" \
	"            }\n" \
	"    }\n" \
	"    if (groomFieldCell > 0.0) {\n" \
	"        vec4 skin = groomField(groomSkin, p);\n" \
	"        if (skin.w < 0.003) {\n" \
	"            float keep = min(groomField(groomSkin, was).w, 0.003);\n" \
	"            if (skin.w < keep) p += skin.xyz / max(length(skin.xyz), 1e-6) * (keep - skin.w);\n" \
	"        }\n" \
	"        if (groomWorn > 0.5) {\n" \
	"            float held = 1.0 - smoothstep(0.018, 0.055, groomField(groomHat, was).w);\n" \
	"            p = mix(p, was, held);\n" \
	"            n = mix(n, faced, held);\n" \
	"        }\n" \
	"    }\n" \
	"}\n"

static const gchar move_vertex[] =
	"in vec4 vertexBoneIndices;\n"
	"in vec4 vertexBoneWeights;\n"
	"out vec2 fragTexCoord2;\n"
	MOTION_GLSL
	"void main() {\n"
	"    vec3 p = vertexPosition;\n"
	"    vec3 n = vertexNormal;\n"
	"    if (groomMotion > 0.0) groomMove(p, n);\n"
	"    float phase = vertexTexCoord2.y * 6.2831853;\n"
	"    float g = 1.0 + groomGusts * (0.6 * sin(lrgTime * 2.1 + phase * 0.35 + p.x * 1.7 + p.z * 1.3) +\n"
	"                                  0.4 * sin(lrgTime * 5.3 + phase));\n"
	"    vec3 w = groomWind * g;\n"
	"    p += w * vertexTexCoord2.x / sqrt(1.0 + dot(w, w));\n"
	"    fragPosition = vec3(matModel * vec4(p, 1.0));\n"
	"    fragTexCoord = vertexTexCoord;\n"
	"    fragTexCoord2 = vec2(0.0);\n"
	"    fragColor = vertexColor;\n"
	"    fragNormal = vec3(matNormal * vec4(n, 0.0));\n"
	"    gl_Position = mvp * vec4(p, 1.0);\n"
	"}\n";

/* into a shadow map: what the shadow renderer's own program writes */
static const gchar cast_fragment[] =
	"void main() {\n"
	"    if (texture(texture0, fragTexCoord).a < 0.5) discard;\n"
	"    float d = casterMode == 1 ? length(fragPosition - casterLight.xyz) / casterLight.w : gl_FragCoord.z;\n"
	"    finalColor = vec4(d, 0.0, 0.0, 1.0);\n"
	"}\n";

/* the same with what water adds: alpha says how smooth it is, 1 dry to 0.6 */
static const gchar wet_fragment[] =
	"void main() {\n"
	"    float gloss = clamp((1.0 - fragColor.a) / 0.4, 0.0, 1.0);\n"
	"    float nlen = length(fragNormal);\n"
	"    vec3 ng = nlen > 0.0 ? fragNormal / nlen : vec3(0.0, 1.0, 0.0);\n"
	"    LrgSurface s = lrg_surface(fragPosition, ng, fragTexCoord, vec4(fragColor.rgb, 1.0));\n"
	"    if (s.albedo.a < alphaCutoff) discard;\n"
	"    s.roughness = mix(s.roughness, 0.22, gloss);\n"
	"    finalColor = lrg_light_surface(fragPosition, ng, fragTexCoord, s);\n"
	"}\n";

static const gchar sway_fragment[] =
	"void main() {\n"
	"    finalColor = lrg_light_shade(fragPosition, fragNormal, fragTexCoord, fragColor);\n"
	"}\n";

static void
drop_models (LrgGroomComponent *self)
{
	guint d;

	for (d = 0; d < N_DETAILS; d++)
	{
		g_clear_pointer (&self->models[d], g_ptr_array_unref);
		g_clear_pointer (&self->materials[d], g_ptr_array_unref);
		g_clear_pointer (&self->drawn[d], g_ptr_array_unref);
		g_clear_pointer (&self->live[d], g_ptr_array_unref);
	}
}

static void
free_live (gpointer live)
{
	_lrg_groom_live_free ((GroomLive *) live);
}

/* the wrapper does not own what it wraps */
static void
drop_numbers (GrlTexture **texture)
{
	if (*texture != NULL && IsWindowReady ())
		rlUnloadTexture (((Texture2D *) grl_texture_get_handle (*texture))->id);
	g_clear_object (texture);
}

static void
unref_or_null (gpointer object)
{
	if (object != NULL)
		g_object_unref (object);
}

/* What is on the graphics card for one layer in one detail.  Hedges and
 * verges of a level are the same groom on the same mesh, so components share
 * these by the name of the coat's files. */
#define UNSEEN (60u)          /* steps without a picture after which hair is worked out as if it were far; chosen */

typedef struct
{
	gchar            *name;       /* NULL for one that is not shared */
	GrlModel         *model;      /* nullable */
	LrgMaterial      *material;
	LrgBoundingBox3D  bounds;
	gfloat            reach;
	guint             triangles;
	guint             users;
} Drawn;

/* only used by the thread that draws */
static GHashTable *shared = NULL;

static void
drawn_unref (gpointer data)
{
	Drawn *drawn = (Drawn *) data;

	if (--drawn->users > 0)
		return;
	if (drawn->name != NULL)
		g_hash_table_remove (shared, drawn->name);
	g_clear_object (&drawn->model);
	g_clear_object (&drawn->material);
	g_free (drawn->name);
	g_free (drawn);
}

static Drawn *
get_drawn (LrgGroomCoat   *coat,
           guint           layer,
           LrgGroomDetail  detail,
           gboolean        bare)
{
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autoptr(GrlImage)    cards = NULL;
	g_autoptr(GError)      error = NULL;
	g_autofree gchar      *name = bare ? NULL : _lrg_groom_coat_get_layer_name (coat, layer, detail);
	Drawn                 *drawn = name != NULL && shared != NULL ? (Drawn *) g_hash_table_lookup (shared, name) : NULL;
	const gfloat          *sway;
	gfloat                 lo[3];
	gfloat                 hi[3];
	guint                  n;
	guint                  k;

	if (drawn != NULL)
	{
		drawn->users++;
		return drawn;
	}
	mesh = _lrg_groom_coat_prepare_layer (coat, layer, detail, &cards);
	drawn = g_new0 (Drawn, 1);
	drawn->users = 1;
	drawn->triangles = lrg_mesh_data_get_n_triangles (mesh);
	if (drawn->triangles > 0)
	{
		/* a coat that changes has its own buffers */
		if (!bare)
			drawn->model = lrg_mesh_data_to_model (mesh, &error);
		if (!bare && drawn->model == NULL)
			g_warning ("LrgGroomComponent: %s", error->message);
		drawn->material = _lrg_groom_coat_make_material (coat, layer, detail, cards);
	}
	if ((drawn->model != NULL || (bare && drawn->triangles > 0)) && lrg_mesh_data_get_bounds (mesh, lo, hi))
	{
		drawn->bounds.min.x = lo[0];
		drawn->bounds.min.y = lo[1];
		drawn->bounds.min.z = lo[2];
		drawn->bounds.max.x = hi[0];
		drawn->bounds.max.y = hi[1];
		drawn->bounds.max.z = hi[2];
		n = lrg_mesh_data_get_n_vertices (mesh);
		sway = lrg_mesh_data_get_uv2 (mesh, NULL);
		for (k = 0; sway != NULL && k < n; k++)
			drawn->reach = MAX (drawn->reach, sway[(gsize) k * 2]);
	}
	if (name != NULL)
	{
		if (shared == NULL)
			shared = g_hash_table_new (g_str_hash, g_str_equal);
		drawn->name = g_steal_pointer (&name);
		g_hash_table_insert (shared, drawn->name, drawn);
	}
	return drawn;
}

/* Builds and uploads one detail; FALSE without a window. */
static gboolean
ensure_models (LrgGroomComponent *self,
               guint              detail)
{
	guint    n = lrg_groom_coat_get_n_layers (self->coat);
	gboolean any = FALSE;
	guint    i;

	if (self->models[detail] != NULL)
		return TRUE;
	if (!IsWindowReady ())
		return FALSE;
	self->models[detail] = g_ptr_array_new_with_free_func (unref_or_null);
	self->materials[detail] = g_ptr_array_new_with_free_func (unref_or_null);
	self->drawn[detail] = g_ptr_array_new_with_free_func (drawn_unref);
	memset (&self->bounds[detail], 0, sizeof self->bounds[detail]);
	self->reach[detail] = 0.0f;
	self->triangles[detail] = 0;
	for (i = 0; i < n; i++)
	{
		Drawn *drawn = get_drawn (self->coat, i, (LrgGroomDetail) detail, is_live (self));

		g_ptr_array_add (self->drawn[detail], drawn);
		self->triangles[detail] += drawn->triangles;
		g_ptr_array_add (self->models[detail], drawn->model != NULL ? g_object_ref (drawn->model) : NULL);
		g_ptr_array_add (self->materials[detail], drawn->material != NULL ? g_object_ref (drawn->material) : NULL);
		if (is_live (self))
		{
			if (self->live[detail] == NULL)
				self->live[detail] = g_ptr_array_new_with_free_func (free_live);
			g_ptr_array_add (self->live[detail], _lrg_groom_live_new (self->coat, i, (LrgGroomDetail) detail, self->water,
			                                                            self->swing != NULL && _lrg_groom_motion_get_layer (self->swing) == i ? self->swing : NULL));
		}
		if (drawn->model != NULL || (is_live (self) && drawn->triangles > 0))
		{
			LrgBoundingBox3D       *b = &self->bounds[detail];
			const LrgBoundingBox3D *own = &drawn->bounds;

			b->min.x = any ? MIN (b->min.x, own->min.x) : own->min.x;
			b->min.y = any ? MIN (b->min.y, own->min.y) : own->min.y;
			b->min.z = any ? MIN (b->min.z, own->min.z) : own->min.z;
			b->max.x = any ? MAX (b->max.x, own->max.x) : own->max.x;
			b->max.y = any ? MAX (b->max.y, own->max.y) : own->max.y;
			b->max.z = any ? MAX (b->max.z, own->max.z) : own->max.z;
			any = TRUE;
			self->reach[detail] = MAX (self->reach[detail], drawn->reach);
		}
	}
	return TRUE;
}

typedef struct
{
	const gchar          *name;
	LrgShaderUniformType  type;
} Wanted;

static const Wanted wanted[] = {
	{ "groomWind", LRG_SHADER_UNIFORM_VEC3 }, { "groomGusts", LRG_SHADER_UNIFORM_FLOAT },
	/* those that move */
	{ "groomMotion", LRG_SHADER_UNIFORM_FLOAT }, { "groomNodes", LRG_SHADER_UNIFORM_FLOAT }, { "groomGuides", LRG_SHADER_UNIFORM_FLOAT }, { "groomTouches", LRG_SHADER_UNIFORM_FLOAT },
	{ "groomFieldLow", LRG_SHADER_UNIFORM_VEC3 }, { "groomFieldCell", LRG_SHADER_UNIFORM_FLOAT }, { "groomFieldSize", LRG_SHADER_UNIFORM_VEC3 },
	{ "groomShifts", LRG_SHADER_UNIFORM_SAMPLER2D }, { "groomSkin", LRG_SHADER_UNIFORM_SAMPLER2D },
	{ "groomWorn", LRG_SHADER_UNIFORM_FLOAT }, { "groomHat", LRG_SHADER_UNIFORM_SAMPLER2D },
	/* those that cast shadows */
	{ "casterMode", LRG_SHADER_UNIFORM_INT }, { "casterLight", LRG_SHADER_UNIFORM_VEC4 }
};

static LrgShaderAsset *
make_shader (const gchar *name,
             const gchar *vertex,
             const gchar *fragment,
             guint        n_uniforms,
             gboolean     lit)
{
	LrgShaderAsset   *shader = lrg_shader_asset_new ();
	g_autoptr(GError) error = NULL;
	guint             i;

	lrg_shader_asset_set_name (shader, name);
	lrg_shader_asset_set_lit (shader, lit);
	lrg_shader_asset_set_source (shader, LRG_SHADER_STAGE_VERTEX, vertex);
	lrg_shader_asset_set_source (shader, LRG_SHADER_STAGE_FRAGMENT, fragment);
	for (i = 0; i < n_uniforms; i++)
	{
		LrgShaderUniform *u = lrg_shader_uniform_new (wanted[i].name, wanted[i].type);

		lrg_shader_asset_add_uniform (shader, u);
		lrg_shader_uniform_free (u);
	}
	if (!lrg_shader_asset_compile (shader, &error))
	{
		g_warning ("LrgGroomComponent: the shader \"%s\" did not compile: %s", name, error->message);
		g_clear_object (&shader);
	}
	return shader;
}

static LrgShaderAsset *
ensure_shader (LrgGroomComponent *self)
{
	if (is_live (self))
	{
		if (!self->wet_shader_tried)
			self->wet_shader = make_shader ("groom-live", move_vertex, wet_fragment, G_N_ELEMENTS (wanted) - 2, TRUE);
		self->wet_shader_tried = TRUE;
		return self->wet_shader;
	}
	if (!self->shader_tried)
		self->shader = make_shader ("groom", sway_vertex, sway_fragment, 2, TRUE);
	self->shader_tried = TRUE;
	return self->shader;
}

static LrgShaderAsset *
ensure_cast_shader (LrgGroomComponent *self)
{
	if (!self->cast_shader_tried)
		self->cast_shader = make_shader ("groom-cast", move_vertex, cast_fragment, G_N_ELEMENTS (wanted), FALSE);
	self->cast_shader_tried = TRUE;
	return self->cast_shader;
}

/* four numbers a texel, as they are */
static GrlTexture *
new_numbers (const gfloat *numbers,
             gint          width,
             gint          height)
{
	Texture2D t;

	memset (&t, 0, sizeof t);
	t.id = rlLoadTexture (numbers, width, height, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, 1);
	t.width = width;
	t.height = height;
	t.mipmaps = 1;
	t.format = PIXELFORMAT_UNCOMPRESSED_R32G32B32A32;
	return grl_texture_new_from_handle (&t);
}

/* The guides on the card, once for each step. */
static void
send_motion (LrgGroomComponent *self)
{
	const GroomField3 *field = _lrg_groom_motion_get_field (self->swing);
	guint              n, m;
	const gfloat      *carry = _lrg_groom_motion_get_carry (self->swing, NULL);

	/* only how many there are: to ask for the shifts would wait for the step that is worked on */
	(void) _lrg_groom_motion_get_combed (self->swing, &n, &m);
	if (self->shifts == NULL)
	{
		self->shifts = new_numbers (carry, (gint) m, (gint) (n * GROOM_CARRY_ROWS));
		self->shown_stamp = _lrg_groom_motion_get_stamp (self->swing);
	}
	else if (self->shown_stamp != _lrg_groom_motion_get_stamp (self->swing))
	{
		UpdateTexture (*(Texture2D *) grl_texture_get_handle (self->shifts), carry);
		self->shown_stamp = _lrg_groom_motion_get_stamp (self->swing);
	}
	if (self->shown_solid != _lrg_groom_motion_get_solid (self->swing))
	{
		/* another skin, or another hat */
		drop_numbers (&self->field);
		drop_numbers (&self->worn);
		self->shown_solid = _lrg_groom_motion_get_solid (self->swing);
	}
	if (self->field == NULL && field->data != NULL)
		self->field = new_numbers (field->data, (gint) field->n[0], (gint) (field->n[1] * field->n[2]));
	if (self->worn == NULL && _lrg_groom_motion_is_worn (self->swing))
		self->worn = new_numbers (_lrg_groom_motion_get_worn (self->swing)->data, (gint) field->n[0], (gint) (field->n[1] * field->n[2]));
}

/* What the vertex stage has to know of the motion of a layer. */
static void
set_motion (LrgGroomComponent *self,
            LrgShaderAsset    *asset,
            GroomLive         *live,
            guint              layer)
{
	gboolean           touches = FALSE;
	const GroomField3 *field;
	guint              n, m;

	if (!is_moving (self, layer) || live == NULL || !_lrg_groom_live_follows (live))
	{
		lrg_shader_asset_set_uniform_float (asset, "groomMotion", 0.0f);
		return;
	}
	send_motion (self);
	field = _lrg_groom_motion_get_field (self->swing);
	(void) _lrg_groom_motion_get_combed (self->swing, &n, &m);
	lrg_shader_asset_set_uniform_float (asset, "groomMotion", self->moves);
	lrg_shader_asset_set_uniform_float (asset, "groomNodes", (gfloat) m);
	(void) _lrg_groom_motion_get_carry (self->swing, &touches);
	lrg_shader_asset_set_uniform_float (asset, "groomGuides", (gfloat) n);
	lrg_shader_asset_set_uniform_float (asset, "groomTouches", touches ? 1.0f : 0.0f);
	lrg_shader_asset_set_uniform_vec3 (asset, "groomFieldLow", field->low[0], field->low[1], field->low[2]);
	lrg_shader_asset_set_uniform_float (asset, "groomFieldCell", self->field != NULL ? field->cell : 0.0f);
	lrg_shader_asset_set_uniform_vec3 (asset, "groomFieldSize", (gfloat) field->n[0], (gfloat) field->n[1], (gfloat) field->n[2]);
	lrg_shader_asset_set_uniform_float (asset, "groomWorn", self->worn != NULL ? 1.0f : 0.0f);
	if (self->worn != NULL)
		lrg_shader_asset_set_uniform_texture (asset, "groomHat", self->worn);
	lrg_shader_asset_set_uniform_texture (asset, "groomShifts", self->shifts);
	if (self->field != NULL)
		lrg_shader_asset_set_uniform_texture (asset, "groomSkin", self->field);
}

static Matrix
to_matrix (const gfloat *f)
{
	Matrix m;

	m.m0 = f[0];   m.m1 = f[1];   m.m2 = f[2];   m.m3 = f[3];
	m.m4 = f[4];   m.m5 = f[5];   m.m6 = f[6];   m.m7 = f[7];
	m.m8 = f[8];   m.m9 = f[9];   m.m10 = f[10]; m.m11 = f[11];
	m.m12 = f[12]; m.m13 = f[13]; m.m14 = f[14]; m.m15 = f[15];
	return m;
}

static gboolean
is_swaying (LrgGroomComponent *self)
{
	return gv_len (gv_load (self->sway)) > 1e-3f;
}

/* The sway in the coat's space, whatever the entity's scale. */
static void
local_wind (LrgGroomComponent *self,
            const gfloat      *world_matrix,
            gfloat            *out)
{
	gfloat inverse[16];

	memset (out, 0, 3 * sizeof (gfloat));
	if (!lrg_math3d_invert (world_matrix, inverse))
		return;
	lrg_math3d_transform_direction (inverse, self->sway, out);
	gv_store (out, gv_scale (gv_unit_or (gv_load (out), gv (0.0f, 0.0f, 0.0f)), gv_len (gv_load (self->sway))));
}

/* A swaying layer, or cards: user_data is the component, params[0] and [1]
 * are the detail and the layer, params[2] is 1 for one that sways, params[3]
 * the share of the strands that is drawn. */
static void
draw_layer (const LrgRenderItem *item,
            LrgRenderCategory    category,
            gpointer             pass_data)
{
	LrgGroomComponent  *self = LRG_GROOM_COMPONENT (item->user_data);
	LrgWorld3DRenderer *renderer = LRG_IS_WORLD3D_RENDERER (pass_data) ? LRG_WORLD3D_RENDERER (pass_data) : NULL;
	guint               detail = (guint) item->params[0];
	guint               layer = (guint) item->params[1];
	LrgMaterial        *material = item->material != NULL ? LRG_MATERIAL (item->material) : NULL;
	Matrix              world = to_matrix (item->world_matrix);
	Material            draw;
	MaterialMap         maps[RAYLIB_MATERIAL_MAPS];
	Shader              shader;
	Model              *model = NULL;
	LrgShaderAsset     *asset = NULL;
	GroomLive          *live = NULL;
	gboolean            lit;
	guint               chunks;
	guint               c;
	gint                all;
	gint                left;
	gint                i;

	if (renderer == NULL)
		return;
	if (self->live[detail] != NULL)
	{
		if (layer >= self->live[detail]->len)
			return;
		live = (GroomLive *) g_ptr_array_index (self->live[detail], layer);
		if (live == NULL || _lrg_groom_live_get_n (live) == 0)
			return;
		model = (Model *) grl_model_get_handle (_lrg_groom_live_get (live, 0));
	}
	else if (self->models[detail] != NULL && layer < self->models[detail]->len &&
	         g_ptr_array_index (self->models[detail], layer) != NULL)
		model = (Model *) grl_model_get_handle ((GrlModel *) g_ptr_array_index (self->models[detail], layer));
	if (model == NULL || model->meshCount == 0)
		return;
	lit = _lrg_world3d_renderer_get_item_shader (renderer, &shader) && category != LRG_RENDER_CATEGORY_SHADOW_CASTER &&
	      (item->params[2] > 0.0f || live != NULL) && (asset = ensure_shader (self)) != NULL;
	/* what reads the depth before the picture would see it where it was combed */
	if (!lit && category != LRG_RENDER_CATEGORY_SHADOW_CASTER && is_moving (self, layer) &&
	    _lrg_world3d_renderer_get_item_pass (renderer) == LRG_WORLD3D_RENDER_PASS_PREPASS)
		return;
	memset (maps, 0, sizeof maps);
	memset (&draw, 0, sizeof draw);
	memcpy (maps, model->materials[0].maps, sizeof maps);
	if (lit)
	{
		gfloat wind[3];

		shader = *(Shader *) grl_shader_get_handle (lrg_shader_asset_get_shader (asset));
		lrg_shader_asset_bind_lights (asset, lrg_world3d_renderer_get_light_set (renderer));
		local_wind (self, item->world_matrix, wind);
		if (live != NULL)
			set_motion (self, asset, live, layer);
		if (is_moving (self, layer))
			gv_store (wind, gv_scale (gv_load (wind), 1.0f - self->moves));
		lrg_shader_asset_set_uniform_vec3 (asset, "groomWind", wind[0], wind[1], wind[2]);
		lrg_shader_asset_set_uniform_float (asset, "groomGusts", self->gusts);
		lrg_shader_asset_set_time (asset, self->time);
		lrg_shader_asset_apply (asset, NULL);
		if (material != NULL)
			lrg_material_apply (material, shader.id);
	}
	else if (category == LRG_RENDER_CATEGORY_SHADOW_CASTER && is_moving (self, layer) && ensure_cast_shader (self) != NULL)
	{
		gint   mode = 0;
		gfloat light[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

		if (_lrg_world3d_renderer_get_item_caster (renderer, &mode, light))
		{
			asset = self->cast_shader;
			shader = *(Shader *) grl_shader_get_handle (lrg_shader_asset_get_shader (asset));
			set_motion (self, asset, live, layer);
			lrg_shader_asset_set_uniform_vec3 (asset, "groomWind", 0.0f, 0.0f, 0.0f);
			lrg_shader_asset_set_uniform_float (asset, "groomGusts", 0.0f);
			lrg_shader_asset_set_uniform_int (asset, "casterMode", mode);
			lrg_shader_asset_set_uniform_vec4 (asset, "casterLight", light[0], light[1], light[2], light[3]);
			lrg_shader_asset_apply (asset, NULL);
		}
	}
	if (material != NULL)
		lrg_material_fill_raylib_maps (material, maps);
	draw.shader = shader;
	draw.maps = maps;
	maps[MATERIAL_MAP_DIFFUSE].color = (Color) { (guint8) (CLAMP (item->color[0], 0.0f, 1.0f) * 255.0f + 0.5f),
	                                             (guint8) (CLAMP (item->color[1], 0.0f, 1.0f) * 255.0f + 0.5f),
	                                             (guint8) (CLAMP (item->color[2], 0.0f, 1.0f) * 255.0f + 0.5f), 255 };
	rlDrawRenderBatchActive ();
	rlDisableBackfaceCulling ();
	if (category == LRG_RENDER_CATEGORY_CUTOUT)
	{
		/* the colour as it is; coverage adds up as with blending */
		rlSetBlendFactorsSeparate (RL_ONE, RL_ZERO, RL_ONE, RL_ONE_MINUS_SRC_ALPHA, RL_FUNC_ADD, RL_FUNC_ADD);
		rlSetBlendMode (RL_BLEND_CUSTOM_SEPARATE);
	}
	world = lrg_draw_cull_mul (world, model->transform);
	chunks = live != NULL ? _lrg_groom_live_get_n (live) : 1;
	all = 0;
	for (c = 0; c < chunks; c++)
	{
		const Model *one = live != NULL ? (const Model *) grl_model_get_handle (_lrg_groom_live_get (live, c)) : model;

		for (i = 0; i < one->meshCount; i++)
			all += one->meshes[i].triangleCount;
	}
	/* a coat in patches is laid eight times over, each an even eighth of it */
	left = (gint) ceilf ((gfloat) all * (live != NULL ? ceilf (item->params[3] * 8.0f) / 8.0f : item->params[3]));
	for (c = 0; c < chunks; c++)
	{
		const Model *one = live != NULL ? (const Model *) grl_model_get_handle (_lrg_groom_live_get (live, c)) : model;

		for (i = 0; i < one->meshCount && left > 0; i++)
		{
			Mesh part = one->meshes[i];

			part.triangleCount = MIN (part.triangleCount, left);
			left -= part.triangleCount;
			DrawMesh (part, draw, world);
		}
	}
	if (category == LRG_RENDER_CATEGORY_CUTOUT)
		rlSetBlendMode (RL_BLEND_ALPHA);
	/* shadow passes choose their own culling and set it per pass */
	if (category != LRG_RENDER_CATEGORY_SHADOW_CASTER)
		rlEnableBackfaceCulling ();
}

void
_lrg_groom_component_leave_out (LrgGroomComponent *self,
                                guint              layer)
{
	if (layer < 64)
		self->without |= G_GUINT64_CONSTANT (1) << layer;
}

LrgMeshData *
_lrg_groom_component_build_layer (LrgGroomComponent  *self,
                                  guint               layer,
                                  LrgGroomDetail      detail,
                                  LrgMaterial       **out_material)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgMeshData *mesh;

	*out_material = NULL;
	if (self->coat == NULL || layer >= lrg_groom_coat_get_n_layers (self->coat) || (layer < 64 && (self->without >> layer & 1) != 0))
		return NULL;
	mesh = self->water != NULL ? lrg_groom_coat_layer_to_wet_mesh (self->coat, layer, detail, self->water) :
	       lrg_groom_coat_layer_to_mesh (self->coat, layer, detail);
	if (is_moving (self, layer))
		(void) lrg_groom_motion_move_mesh (self->swing, mesh, detail, self->moves);
	if (is_swaying (self) && !is_moving (self, layer) && entity != NULL)
	{
		gfloat matrix[16];
		gfloat wind[3];

		lrg_entity3d_get_world_matrix (entity, matrix);
		local_wind (self, matrix, wind);
		lrg_groom_sway_mesh (mesh, NULL, wind, self->gusts, self->time);
	}
	*out_material = _lrg_groom_component_get_layer_material (self, layer, detail);
	return mesh;
}

guint64
_lrg_groom_component_get_layer_serial (LrgGroomComponent *self,
                                       guint              layer)
{
	return self->coat != NULL && self->water == NULL && self->swing == NULL && !is_swaying (self) ? _lrg_groom_coat_get_layer_serial (self->coat, layer) : 0;
}

LrgMaterial *
_lrg_groom_component_get_layer_material (LrgGroomComponent *self,
                                         guint              layer,
                                         LrgGroomDetail     detail)
{
	LrgMaterial *own = layer < self->own_materials->len ? (LrgMaterial *) g_ptr_array_index (self->own_materials, layer) : NULL;

	if (own != NULL)
		return (LrgMaterial *) g_object_ref (own);
	return self->coat != NULL ? lrg_groom_coat_create_material (self->coat, layer, detail) : NULL;
}

/* How many of the strands are drawn, from the nearest point of the coat. */
static gfloat
drawn_share (LrgGroomComponent      *self,
             LrgRenderList          *list,
             const LrgBoundingBox3D *box)
{
	gfloat eye[3], x, y, z, away;

	if (!(self->thin_distance > 0.0f))
		return 1.0f;
	lrg_render_list_get_eye (list, eye);
	x = eye[0] - CLAMP (eye[0], box->min.x, box->max.x);
	y = eye[1] - CLAMP (eye[1], box->min.y, box->max.y);
	z = eye[2] - CLAMP (eye[2], box->min.z, box->max.z);
	away = sqrtf (x * x + y * y + z * z);
	return away > self->thin_distance ? MAX (self->thin_distance / away, 0.125f) : 1.0f;
}

/* The items of one detail: what is seen, what casts the shadows, or both. */
static void
collect_detail (LrgGroomComponent   *self,
                LrgRenderList       *list,
                const LrgRenderItem *entity_item,
                guint                detail,
                guint                shadow_flags)
{
	LrgRenderItem    base = *entity_item;
	LrgBoundingBox3D local = self->bounds[detail];
	gboolean         swaying = is_swaying (self);
	/* the formula never moves a vertex further than this, in any wind */
	gfloat           pad = swaying ? self->reach[detail] : 0.0f;
	guint            i;

	/* a strand reaches no further than it is long */
	if (self->swing != NULL)
		pad = MAX (pad, _lrg_groom_motion_get_length (self->swing));
	/* what looks different since the last picture, before anything of it is drawn */
	for (i = 0; self->live[detail] != NULL && i < self->live[detail]->len; i++)
		if (g_ptr_array_index (self->live[detail], i) != NULL)
			self->sent += _lrg_groom_live_update ((GroomLive *) g_ptr_array_index (self->live[detail], i));

	local.min.x -= pad;
	local.min.y -= pad;
	local.min.z -= pad;
	local.max.x += pad;
	local.max.y += pad;
	local.max.z += pad;
	lrg_render_item_set_local_bounds (&base, &local);

	for (i = 0; i < self->models[detail]->len; i++)
	{
		LrgRenderItem item = base;
		LrgMaterial  *material = i < self->own_materials->len ? (LrgMaterial *) g_ptr_array_index (self->own_materials, i) : NULL;
		guint         flags = LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED | LRG_RENDER_ITEM_FLAG_RECEIVE_SHADOW | shadow_flags;
		gboolean      custom = swaying;

		if (i < 64 && (self->without >> i & 1) != 0)
			continue;
		if (self->live[detail] != NULL ? g_ptr_array_index (self->live[detail], i) == NULL :
		    g_ptr_array_index (self->models[detail], i) == NULL)
			continue;
		if (self->live[detail] != NULL)
			custom = TRUE;
		if (material == NULL)
			material = (LrgMaterial *) g_ptr_array_index (self->materials[detail], i);
		if (material != NULL && lrg_material_get_blend_mode (material) == LRG_MATERIAL_BLEND_CUTOUT)
		{
			flags |= LRG_RENDER_ITEM_FLAG_CUTOUT;
			custom = TRUE;
		}
		item.flags = (LrgRenderItemFlags) flags;
		item.material = material;
		if (material != NULL)
			lrg_material_get_base_color (material, item.color);
		item.sort_key = ((guint64) (custom ? LRG_RENDER_ITEM_CUSTOM : LRG_RENDER_ITEM_MODEL) << 56) | (guint64) (0x200u + i);
		if (custom)
		{
			item.kind = LRG_RENDER_ITEM_CUSTOM;
			item.draw_func = draw_layer;
			item.user_data = self;
			item.params[0] = (gfloat) detail;
			item.params[1] = (gfloat) i;
			item.params[2] = swaying ? 1.0f : 0.0f;
			item.params[3] = drawn_share (self, list, &item.bounds);
		}
		else
		{
			item.kind = LRG_RENDER_ITEM_MODEL;
			item.model = g_ptr_array_index (self->models[detail], i);
		}
		if (lrg_render_list_accepts (list, &item))
			lrg_render_list_add (list, &item);
	}
}

static void
lrg_groom_component_collect_render (LrgComponent  *component,
                                    LrgRenderList *list)
{
	LrgGroomComponent *self = LRG_GROOM_COMPONENT (component);
	LrgEntity3D       *entity = lrg_component_get_entity (component);
	LrgRenderItem      base;
	gfloat             eye[3];
	guint              detail;
	guint              shadow;

	if (entity == NULL || self->coat == NULL)
		return;
	lrg_render_list_get_eye (list, eye);
	lrg_render_item_init_for_entity (&base, entity, component);
	self->away = gv_len (gv_sub (gv_load (eye), gv_load (base.world_matrix + 12)));
	self->was_drawn = TRUE;
	self->unseen = 0;
	detail = (guint) lrg_groom_component_select_detail (self, self->away);
	if (!ensure_models (self, detail))
		return;
	if (self->layer >= 0)
		base.layer = (guint) self->layer;
	shadow = MAX (detail, (guint) self->shadow_detail);
	if (!self->cast_shadows)
		collect_detail (self, list, &base, detail, 0);
	/* tubes of few sides can be more triangles than cards */
	else if (shadow == detail || !ensure_models (self, shadow) ||
	         self->triangles[shadow] >= self->triangles[detail])
		collect_detail (self, list, &base, detail, LRG_RENDER_ITEM_FLAG_CAST_SHADOW);
	else
	{
		collect_detail (self, list, &base, detail, 0);
		collect_detail (self, list, &base, shadow,
		                LRG_RENDER_ITEM_FLAG_CAST_SHADOW | LRG_RENDER_ITEM_FLAG_SHADOW_ONLY);
	}
}

gboolean
_lrg_groom_component_get_tint (LrgGroomComponent *self,
                               gfloat            *out)
{
	if (self->coat == NULL || self->tint_skin)
		return FALSE;
	_lrg_groom_coat_get_tint (self->coat, out);
	return out[3] > 0.0f;
}

static LrgMeshRendererComponent *
get_renderer (LrgGroomComponent *self)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent *renderer = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;

	return renderer != NULL ? LRG_MESH_RENDERER_COMPONENT (renderer) : NULL;
}

/* Gives the skin the colours back that it had before the coat of a file
 * tinted it.  A mesh that was set since is left alone. */
static void
untint_skin (LrgGroomComponent *self)
{
	LrgMeshRendererComponent *renderer = self->tinted != 0 ? get_renderer (self) : NULL;
	g_autofree gfloat        *colors = (gfloat *) g_steal_pointer (&self->skin_colors);

	if (renderer != NULL && _lrg_mesh_renderer_component_get_mesh_data_serial (renderer) == self->tinted)
	{
		g_autoptr(LrgMeshData) skin = lrg_mesh_data_copy (lrg_mesh_renderer_component_get_mesh_data (renderer));

		if (colors != NULL)
			lrg_mesh_data_set_colors (skin, colors, (gsize) lrg_mesh_data_get_n_vertices (skin) * 4);
		else
			lrg_mesh_data_remove_attribute (skin, LRG_MESH_ATTRIBUTE_COLOR);
		lrg_mesh_renderer_component_set_mesh_data (renderer, skin);
	}
	self->tinted = 0;
}

/* Takes away what the file gave, for another one or none. */
static void
shed_coat (LrgGroomComponent *self)
{
	untint_skin (self);
	if (self->from_file)
		lrg_groom_component_set_coat (self, NULL);
}

/* Grows the coat of the groom file on the mesh of the entity. */
static void
grow_coat (LrgGroomComponent *self)
{
	LrgMeshRendererComponent *renderer;
	const LrgMeshData        *mesh;
	g_autoptr(LrgMeshData)    skin = NULL;
	g_autoptr(LrgGroomCoat)   coat = NULL;
	g_autoptr(GError)         error = NULL;

	if (self->grown || self->groom == NULL || (self->coat != NULL && !self->from_file))
		return;
	renderer = get_renderer (self);
	if (renderer == NULL || lrg_mesh_renderer_component_get_mesh_data (renderer) == NULL)
		return;
	self->grown = TRUE;
	/* the coat of the file before was drawn until now */
	shed_coat (self);
	mesh = lrg_mesh_renderer_component_get_mesh_data (renderer);
	coat = _lrg_groom_grow_file (self->groom, mesh, &error);
	if (coat == NULL)
	{
		g_warning ("groom3d: %s", error->message);
		return;
	}
	if (self->tint_skin)
	{
		const gfloat *colors = lrg_mesh_data_get_colors (mesh, NULL);

		if (colors != NULL)
			self->skin_colors = (gfloat *) g_memdup2 (colors, (gsize) lrg_mesh_data_get_n_vertices (mesh) * 4 * sizeof (gfloat));
		skin = lrg_mesh_data_copy (mesh);
		lrg_groom_coat_tint_skin (coat, skin);
		lrg_mesh_renderer_component_set_mesh_data (renderer, skin);
		self->tinted = _lrg_mesh_renderer_component_get_mesh_data_serial (renderer);
	}
	lrg_groom_component_set_coat (self, coat);
	self->from_file = TRUE;
	/* while the level loads, where the asset cache has them at hand */
	if (IsWindowReady ())
	{
		(void) ensure_models (self, (guint) MAX (self->best, LRG_GROOM_DETAIL_CARD));
		if (self->cast_shadows)
			(void) ensure_models (self, MAX ((guint) LRG_GROOM_DETAIL_CARD, (guint) self->shadow_detail));
	}
}

static void
lrg_groom_component_attached (LrgComponent *component,
                              LrgEntity3D  *entity)
{
	grow_coat (LRG_GROOM_COMPONENT (component));
}

static void
lrg_groom_component_update (LrgComponent *component,
                            gfloat        delta)
{
	LrgGroomComponent *self = LRG_GROOM_COMPONENT (component);
	LrgEntity3D       *entity = lrg_component_get_entity (component);
	gfloat             target[3];
	guint              i;

	grow_coat (self);
	if (!isfinite (delta) || delta <= 0.0f)
		return;
	self->time = fmodf (self->time + delta, GUST_PERIOD);
	memcpy (target, self->wind, sizeof target);
	if (entity != NULL)
	{
		LrgRenderItem at;

		lrg_render_item_init_for_entity (&at, entity, component);
		for (i = 0; i < 3; i++)
		{
			/* the coat stays behind when the body moves; a jump across the
			 * level is not motion */
			gfloat v = self->has_last ? (at.world_matrix[12 + i] - self->last[i]) / delta : 0.0f;

			self->last[i] = at.world_matrix[12 + i];
			target[i] -= CLAMP (v, -30.0f, 30.0f) * self->motion;
		}
		self->has_last = TRUE;
	}
	for (i = 0; i < 3; i++)
	{
		/* a spring that overshoots a little, in steps small enough for it */
		gfloat left = MIN (delta, 0.25f);

		while (left > 0.0f)
		{
			gfloat dt = MIN (left, 1.0f / 120.0f);

			self->speed[i] += ((target[i] - self->sway[i]) * 60.0f - self->speed[i] * 7.0f) * dt;
			self->sway[i] += self->speed[i] * dt;
			left -= dt;
		}
	}
}

static void
drop_own_motion (LrgGroomComponent *self)
{
	self->motion_failed = FALSE;
	if (self->own_motion)
		lrg_groom_component_set_motion (self, NULL);
}

/* As far as strands lie from the skin that they wet, and that is seen between them, m */
#define NEAR_HAIR (0.018f)
#define TOUCHES   (3u)      /* strands a spot of skin knows */

/* The wet hair that lies on a spot of skin wets it, wherever it grows. */
typedef struct _Damp
{
	guint  cell[TOUCHES];   /* where those strands are rooted */
	gfloat much[TOUCHES];   /* 1 where one lies on it, 0 from NEAR_HAIR on */
} Damp;

/* Points of hair as it hangs and where each has its root. */
static GArray *
find_hair_points (LrgGroomComponent *self,
                  GArray            *cells)
{
	GArray              *points = g_array_new (FALSE, FALSE, 3 * sizeof (gfloat));
	LrgConditionSurface *surface = lrg_coat_water_get_surface (self->water);
	const guint          n_layers = lrg_groom_coat_get_n_layers (self->coat);
	guint                l, i, j, n = 0, m = 0;

	for (l = 0; l < n_layers; l++)
	{
		const GroomCoatLayer *layer = _lrg_groom_coat_peek_layer (self->coat, l);
		const gboolean        hangs = self->swing != NULL && _lrg_groom_motion_get_layer (self->swing) == l;
		const gfloat         *rests = hangs ? _lrg_groom_motion_get_rests (self->swing, &n, &m) : NULL;
		/* the first ones are spread evenly */
		const guint           many = rests != NULL ? n : MIN (layer->n_strands, 400u);
		const guint           nodes = rests != NULL ? 2 * m - 1 : layer->n_points;

		for (i = 0; i < many; i++)
		{
			gfloat root[3], at[3];
			guint  cell;

			gv_store (root, layer->strands[i].root);
			cell = lrg_condition_surface_find_cell (surface, root);
			for (j = 0; j < nodes; j++)
			{
				if (rests != NULL)
				{
					const gfloat *a = rests + ((gsize) i * m + j / 2) * 3, *b = rests + ((gsize) i * m + (j + 1) / 2) * 3;

					gv_store (at, gv_mix (gv_load (a), gv_load (b), 0.5f));
				}
				else
					gv_store (at, layer->points[(gsize) i * layer->n_points + j]);
				g_array_append_vals (points, at, 1);
				g_array_append_val (cells, cell);
			}
		}
	}
	return points;
}

/* The skin below and beside the hair. */
static void
find_scalp (LrgGroomComponent *self)
{
	const LrgMeshData    *skin = _lrg_groom_coat_peek_skin (self->coat);
	LrgConditionSurface  *surface = lrg_coat_water_get_surface (self->water);
	const guint           n = lrg_mesh_data_get_n_vertices (skin), n_cells = lrg_condition_surface_get_n_cells (surface);
	const gfloat         *p = lrg_mesh_data_get_positions (skin, NULL);
	g_autoptr(GArray)     cells = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autoptr(GArray)     points = find_hair_points (self, cells);
	const guint32        *t;
	g_autofree gboolean  *drop = NULL;
	gsize                 n_t, k;
	guint                 v, i, j, h;

	self->scalp = lrg_mesh_data_copy (skin);
	self->damps = g_new0 (Damp, MAX (n_cells, 1));
	for (v = 0; v < n_cells; v++)
	{
		gfloat at[3];

		(void) lrg_condition_surface_get_cell (surface, v, at, NULL);
		for (i = 0; i < points->len; i++)
		{
			const GroomV3 d = gv_sub (gv_load ((const gfloat *) (gconstpointer) points->data + (gsize) i * 3), gv_load (at));
			const gfloat  much = 1.0f - groom_smooth (0.3f * NEAR_HAIR, NEAR_HAIR, gv_len (d));
			const guint   cell = g_array_index (cells, guint, i);
			Damp         *damp = &self->damps[v];

			if (!(much > damp->much[TOUCHES - 1]))
				continue;
			/* each strand once, the nearest first */
			for (j = 0; j < TOUCHES - 1 && damp->much[j] > 0.0f && damp->cell[j] != cell; j++)
				;
			if (damp->much[j] > 0.0f && damp->cell[j] == cell && damp->much[j] >= much)
				continue;
			damp->cell[j] = cell;
			damp->much[j] = much;
			for (h = j; h > 0 && damp->much[h] > damp->much[h - 1]; h--)
			{
				const Damp was = *damp;

				damp->cell[h] = was.cell[h - 1];
				damp->much[h] = was.much[h - 1];
				damp->cell[h - 1] = was.cell[h];
				damp->much[h - 1] = was.much[h];
			}
		}
	}
	t = lrg_mesh_data_get_indices (self->scalp, &n_t);
	drop = g_new0 (gboolean, MAX (n_t / 3, 1));
	for (k = 0; k + 2 < n_t; k += 3)
	{
		drop[k / 3] = TRUE;
		for (j = 0; j < 3 && drop[k / 3]; j++)
			if (t[k + j] < n)
				drop[k / 3] = !(self->damps[lrg_condition_surface_find_cell (surface, p + (gsize) t[k + j] * 3)].much[0] > 0.0f);
	}
	(void) lrg_mesh_data_remove_triangles (self->scalp, drop, (guint) (n_t / 3));
	(void) lrg_mesh_data_remove_unused_vertices (self->scalp);
}

static void
damp_at (gpointer          component,
         guint             cell,
         LrgConditionLook *look)
{
	static const gfloat dark[3] = { 0.10f, 0.06f, 0.04f };
	LrgGroomComponent  *self = LRG_GROOM_COMPONENT (component);
	gdouble             much = 0.0;
	guint               i;

	/* where no hair is water runs off */
	for (i = 0; i < TOUCHES; i++)
		if (self->damps[cell].much[i] > 0.0f)
			much = MAX (much, self->damps[cell].much[i] * _lrg_coat_water_get_skin_dark (self->water, self->damps[cell].cell[i]));
	memset (look, 0, sizeof *look);
	look->roughness = 1.0f;
	lrg_condition_look_put (look, dark, much, 0.25);
}

static void
drop_scalp (LrgGroomComponent *self)
{
	g_clear_pointer (&self->damp, _lrg_condition_skin_free);
	g_clear_pointer (&self->scalp, lrg_mesh_data_free);
	g_clear_pointer (&self->damps, g_free);
}

/* A skin with joints gets none, unless somebody says how those stand. */
static void
show_damp_skin (LrgGroomComponent *self,
                LrgEntity3D       *entity)
{
	if (self->water == NULL || self->coat == NULL ||
	    (!self->bends && lrg_mesh_data_get_joints (_lrg_groom_coat_peek_skin (self->coat), NULL) != NULL))
		return;
	if (self->scalp == NULL)
		find_scalp (self);
	_lrg_condition_skin_update_over (&self->damp, entity, self->scalp, lrg_coat_water_get_surface (self->water), self->time, damp_at, self);
}

void
_lrg_groom_component_bend_skin (LrgGroomComponent *self,
                                const gfloat      *pose,
                                guint              n_joints,
                                const gfloat      *frame)
{
	self->bends = TRUE;
	_lrg_condition_skin_bend (self->damp, pose, n_joints, frame);
}

/* m from the camera of the level, 0 where there is none */
static gfloat
find_away (LrgEntity3D *entity)
{
	LrgWorld3D            *world = lrg_entity3d_get_world (entity);
	LrgCamera             *camera = world != NULL ? lrg_world3d_get_active_camera (world) : NULL;
	g_autoptr(GrlVector3)  eye = NULL;

	if (camera == NULL || !LRG_IS_CAMERA3D (camera))
		return 0.0f;
	eye = lrg_camera3d_get_position (LRG_CAMERA3D (camera));
	return gv_len (gv_sub (gv (eye->x, eye->y, eye->z), gv_load (lrg_entity3d_peek_world_matrix (entity) + 12)));
}

/* Where the part "strands" is on, hair gets guides of its own; where it is not, they go. */
static void
ensure_motion (LrgGroomComponent *self,
               LrgEntity3D       *entity)
{
	LrgMeshRendererComponent  *renderer;
	g_autoptr(LrgGroomMotion)  motion = NULL;
	g_autoptr(GError)          error = NULL;
	guint                      i, n, layer = G_MAXUINT;

	if (self->asked != lrg_substance_parts_get_generation () || self->asked == 0)
	{
		self->asked = lrg_substance_parts_get_generation ();
		self->swings = lrg_substance_part_is_on (G_OBJECT (entity), "strands");
		if (self->own_motion && self->swings)
			lrg_groom_motion_set_owner (self->swing, G_OBJECT (entity));
	}
	if (!self->swings || self->guides == 0)
	{
		if (self->own_motion)
			lrg_groom_component_set_motion (self, NULL);
		return;
	}
	/* One whom nobody has come near gets none.  As long as nothing has been drawn that is known by the
	 * camera of the level alone; without one, as in a test, everybody has it. */
	if (self->swing != NULL || self->motion_failed || self->coat == NULL ||
	    (self->was_drawn ? self->away : find_away (entity)) > self->motion_distance)
		return;
	n = lrg_groom_coat_get_n_layers (self->coat);
	for (i = 0; i < n && layer == G_MAXUINT; i++)
		if (self->motion_layer != NULL ? g_strcmp0 (lrg_groom_coat_get_layer_name (self->coat, i), self->motion_layer) == 0 :
		    lrg_groom_coat_get_layer_kind (self->coat, i) == LRG_GROOM_KIND_HAIR)
			layer = i;
	self->motion_failed = TRUE;
	if (layer == G_MAXUINT)
	{
		if (self->motion_layer != NULL)
			g_warning ("groom3d: the coat has no layer \"%s\" to move", self->motion_layer);
		return;
	}
	motion = lrg_groom_motion_new (self->coat, layer, self->guides, self->motion_material, &error);
	if (motion == NULL)
	{
		g_warning ("groom3d: %s", error->message);
		return;
	}
	renderer = get_renderer (self);
	if (renderer != NULL)
		lrg_groom_motion_set_skin (motion, lrg_mesh_renderer_component_get_mesh_data (renderer));
	lrg_groom_motion_set_owner (motion, G_OBJECT (entity));
	lrg_groom_component_set_motion (self, motion);
	self->own_motion = TRUE;
	self->motion_failed = FALSE;
}

/* GroomNearFunc: hair touches all there is in the level */
static void
near_level (LrgGroomMotion *motion,
            GroomSpots     *spots,
            gfloat          dt,
            gpointer        data)
{
	LrgGroomComponent *self = LRG_GROOM_COMPONENT (data);
	LrgWorld3D        *world = lrg_component_get_world3d (LRG_COMPONENT (self));

	if (world != NULL)
		_lrg_groom_near_world (spots, world, motion, self->whose != NULL ? self->whose : lrg_component_get_entity (LRG_COMPONENT (self)), dt);
}

static gboolean
watch_level (LrgGroomMotion *motion,
             const gfloat   *low,
             const gfloat   *high,
             gpointer        data)
{
	LrgGroomComponent *self = LRG_GROOM_COMPONENT (data);
	LrgWorld3D        *world = lrg_component_get_world3d (LRG_COMPONENT (self));

	(void) motion;
	return world != NULL && _lrg_groom_near_comes (world, self->whose != NULL ? self->whose : lrg_component_get_entity (LRG_COMPONENT (self)), low, high);
}

void
_lrg_groom_component_set_whose (LrgGroomComponent *self,
                                LrgEntity3D       *whose)
{
	g_set_weak_pointer (&self->whose, whose);
}

static void
lrg_groom_component_late_update (LrgComponent *component,
                                 gfloat        delta)
{
	LrgGroomComponent *self = LRG_GROOM_COMPONENT (component);
	LrgEntity3D       *entity = lrg_component_get_entity (component);
	LrgWorld3D        *world = lrg_component_get_world3d (component);
	const gfloat      *m;

	if (entity == NULL || !isfinite (delta) || delta <= 0.0f)
		return;
	ensure_motion (self, entity);
	if (self->swing == NULL)
		show_damp_skin (self, entity);
	if (self->swing == NULL)
		return;
	/* the sway takes over evenly in the last quarter of the way */
	self->moves = 1.0f - groom_smooth (0.75f * self->motion_distance, self->motion_distance, self->away);
	if (!(self->moves > 0.0f))
		return;
	m = lrg_entity3d_peek_world_matrix (entity);
	if (self->own_motion)
	{
		LrgAirFlowComponent *air = world != NULL ? lrg_air_flow_component_find (world) : NULL;
		LrgAirFlow          *flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
		LrgAirSample         s;

		if (flow != NULL && lrg_air_flow_sample (flow, m + 12, &s))
			lrg_groom_motion_set_wind (self->swing, s.velocity[0], s.velocity[1], s.velocity[2]);
		else
			/* the wind of the sway has no unit: 1 lays a coat half over, which some 8 m/s
			 * do to hair */
			lrg_groom_motion_set_wind (self->swing, 8.0f * self->wind[0], 8.0f * self->wind[1], 8.0f * self->wind[2]);
		if (self->water != NULL)
		{
			gdouble level, speed;

			_lrg_coat_water_get_bath (self->water, &level, &speed);
			lrg_groom_motion_set_bath (self->swing, level, NULL);
		}
	}
	/* 3 m, and a little more to go back */
	self->is_far = self->away > (self->is_far ? 3.0f : 3.3f);
	self->thin = self->away > (self->thin > 2u ? 4.7f : 5.0f) ? 4u : self->away > (self->thin > 1u ? 3.0f : 3.3f) ? 2u : 1u;
	/* Nobody has looked for a second: it hangs on, as coarse as from afar.  Where nothing is ever drawn
	 * it stays as fine as it was, for whoever reads its numbers. */
	if (self->was_drawn && self->unseen < UNSEEN)
		self->unseen++;
	if (self->unseen >= UNSEEN)
		_lrg_groom_motion_set_far (self->swing, TRUE, 4u);
	else
		_lrg_groom_motion_set_far (self->swing, self->is_far, self->thin);
	_lrg_groom_near_enter (self->swing, world);
	_lrg_groom_motion_set_apart (self->swing, TRUE);
	_lrg_groom_motion_set_near (self->swing, world != NULL ? near_level : NULL, self);
	_lrg_groom_motion_set_watch (self->swing, world != NULL ? watch_level : NULL, self);
	lrg_groom_motion_step (self->swing, m, delta);
	/* after the first step it is known where hair hangs */
	show_damp_skin (self, entity);
}

static void
lrg_groom_component_dispose (GObject *object)
{
	LrgGroomComponent *self = LRG_GROOM_COMPONENT (object);

	drop_models (self);
	g_clear_object (&self->coat);
	g_clear_object (&self->water);
	g_clear_object (&self->shader);
	g_clear_object (&self->wet_shader);
	g_clear_object (&self->cast_shader);
	drop_scalp (self);
	if (self->swing != NULL)
	{
		_lrg_groom_motion_set_near (self->swing, NULL, NULL);
		_lrg_groom_motion_set_watch (self->swing, NULL, NULL);
	}
	g_clear_weak_pointer (&self->whose);
	g_clear_object (&self->swing);
	drop_numbers (&self->shifts);
	drop_numbers (&self->field);
	drop_numbers (&self->worn);
	if (self->own_materials != NULL)
		g_ptr_array_set_size (self->own_materials, 0);
	G_OBJECT_CLASS (lrg_groom_component_parent_class)->dispose (object);
}

static void
lrg_groom_component_finalize (GObject *object)
{
	LrgGroomComponent *self = LRG_GROOM_COMPONENT (object);

	g_ptr_array_unref (self->own_materials);
	g_free (self->groom);
	g_free (self->motion_material);
	g_free (self->motion_layer);
	g_free (self->skin_colors);
	G_OBJECT_CLASS (lrg_groom_component_parent_class)->finalize (object);
}

static void
lrg_groom_component_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgGroomComponent *self = LRG_GROOM_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_COAT:            g_value_set_object (value, self->coat); break;
	case PROP_BEST_DETAIL:     g_value_set_enum (value, self->best); break;
	case PROP_CARD_DISTANCE:   g_value_set_float (value, self->card_distance); break;
	case PROP_SIMPLE_DISTANCE: g_value_set_float (value, self->simple_distance); break;
	case PROP_GUSTS:           g_value_set_float (value, self->gusts); break;
	case PROP_MOTION_RESPONSE: g_value_set_float (value, self->motion); break;
	case PROP_CAST_SHADOWS:    g_value_set_boolean (value, self->cast_shadows); break;
	case PROP_SHADOW_DETAIL:   g_value_set_enum (value, self->shadow_detail); break;
	case PROP_THIN_DISTANCE:   g_value_set_float (value, self->thin_distance); break;
	case PROP_LAYER:           g_value_set_int (value, self->layer); break;
	case PROP_GROOM_PATH:      g_value_set_string (value, self->groom); break;
	case PROP_TINT_SKIN:       g_value_set_boolean (value, self->tint_skin); break;
	case PROP_GUIDES:          g_value_set_uint (value, self->guides); break;
	case PROP_MOTION_MATERIAL: g_value_set_string (value, self->motion_material); break;
	case PROP_MOTION_LAYER:    g_value_set_string (value, self->motion_layer); break;
	case PROP_MOTION_DISTANCE: g_value_set_float (value, self->motion_distance); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_groom_component_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgGroomComponent *self = LRG_GROOM_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_COAT:
		lrg_groom_component_set_coat (self, g_value_get_object (value));
		return;
	case PROP_BEST_DETAIL:     self->best = g_value_get_enum (value); break;
	case PROP_CARD_DISTANCE:   self->card_distance = g_value_get_float (value); break;
	case PROP_SIMPLE_DISTANCE: self->simple_distance = g_value_get_float (value); break;
	case PROP_GUSTS:           self->gusts = g_value_get_float (value); break;
	case PROP_MOTION_RESPONSE: self->motion = g_value_get_float (value); break;
	case PROP_CAST_SHADOWS:    self->cast_shadows = g_value_get_boolean (value); break;
	case PROP_SHADOW_DETAIL:   self->shadow_detail = (LrgGroomDetail) g_value_get_enum (value); break;
	case PROP_THIN_DISTANCE:   self->thin_distance = g_value_get_float (value); break;
	case PROP_LAYER:           self->layer = g_value_get_int (value); break;
	case PROP_GUIDES:          self->guides = g_value_get_uint (value); drop_own_motion (self); break;
	case PROP_MOTION_MATERIAL: g_set_str (&self->motion_material, g_value_get_string (value)); drop_own_motion (self); break;
	case PROP_MOTION_LAYER:    g_set_str (&self->motion_layer, g_value_get_string (value)); drop_own_motion (self); break;
	case PROP_MOTION_DISTANCE: self->motion_distance = g_value_get_float (value); break;
	case PROP_GROOM_PATH:
		if (!g_set_str (&self->groom, g_value_get_string (value)))
			return;
		self->grown = FALSE;
		if (self->groom == NULL)
			shed_coat (self);
		break;
	case PROP_TINT_SKIN:
		if (self->tint_skin == g_value_get_boolean (value))
			return;
		self->tint_skin = g_value_get_boolean (value);
		/* the coat is there again at once, from the asset cache */
		if (self->from_file)
			self->grown = FALSE;
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	g_object_notify_by_pspec (object, pspec);
}

static void
lrg_groom_component_class_init (LrgGroomComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->dispose = lrg_groom_component_dispose;
	object_class->finalize = lrg_groom_component_finalize;
	object_class->get_property = lrg_groom_component_get_property;
	object_class->set_property = lrg_groom_component_set_property;
	component_class->collect_render = lrg_groom_component_collect_render;
	component_class->update = lrg_groom_component_update;
	component_class->late_update = lrg_groom_component_late_update;
	component_class->attached_entity = lrg_groom_component_attached;

	/**
	 * LrgGroomComponent:coat:
	 *
	 * The coat drawn.
	 *
	 * Since: 0.34
	 */
	properties[PROP_COAT] = g_param_spec_object ("coat", NULL, "Coat", LRG_TYPE_GROOM_COAT, rw);

	/**
	 * LrgGroomComponent:best-detail:
	 *
	 * The detail drawn up close.  Full strands are for close-ups: a coat of
	 * them has millions of triangles.
	 *
	 * Since: 0.34
	 */
	properties[PROP_BEST_DETAIL] = g_param_spec_enum ("best-detail", NULL, "Detail up close", LRG_TYPE_GROOM_DETAIL,
	                                                  LRG_GROOM_DETAIL_CARD, rw);

	/**
	 * LrgGroomComponent:card-distance:
	 *
	 * Beyond this distance full strands become cards.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CARD_DISTANCE] = g_param_spec_float ("card-distance", NULL, "Where full strands end", 0.0f,
	                                                     G_MAXFLOAT, 4.0f, rw);

	/**
	 * LrgGroomComponent:simple-distance:
	 *
	 * Beyond this distance everything is drawn in the simple form.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SIMPLE_DISTANCE] = g_param_spec_float ("simple-distance", NULL, "Where cards end", 0.0f,
	                                                       G_MAXFLOAT, 25.0f, rw);

	/**
	 * LrgGroomComponent:gusts:
	 *
	 * How unsteady the wind is.
	 *
	 * Since: 0.34
	 */
	properties[PROP_GUSTS] = g_param_spec_float ("gusts", NULL, "Unsteadiness of the wind", 0.0f, 1.0f, 0.5f, rw);

	/**
	 * LrgGroomComponent:motion-response:
	 *
	 * How far the coat stays behind the moving entity: the sway per unit of
	 * speed.  0 turns it off.
	 *
	 * Since: 0.34
	 */
	properties[PROP_MOTION_RESPONSE] = g_param_spec_float ("motion-response", NULL, "Sway per unit of speed", 0.0f,
	                                                       10.0f, 0.05f, rw);

	/**
	 * LrgGroomComponent:cast-shadows:
	 *
	 * Whether the coat casts shadows.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CAST_SHADOWS] = g_param_spec_boolean ("cast-shadows", NULL, "Cast shadows", TRUE, rw);

	/**
	 * LrgGroomComponent:shadow-detail:
	 *
	 * The detail that casts the shadows, when it is simpler than the one
	 * that is seen.  Every shadow map draws the coat again, and a strand is
	 * thinner than a pixel of most of them.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SHADOW_DETAIL] = g_param_spec_enum ("shadow-detail", NULL, "Detail of the shadows",
	                                                    LRG_TYPE_GROOM_DETAIL, LRG_GROOM_DETAIL_SIMPLE, rw);

	/**
	 * LrgGroomComponent:thin-distance:
	 *
	 * Beyond this distance fewer and fewer strands are drawn, half of them at
	 * twice the distance and never less than an eighth.  Their order is evenly
	 * spread, so the coat gets thinner everywhere and nothing pops.  For grass
	 * and leaves, whose cut-out cards are drawn one by one; best with
	 * #LrgGroomComponent:tint-skin.  0 draws them all.
	 *
	 * Since: 0.34
	 */
	properties[PROP_THIN_DISTANCE] = g_param_spec_float ("thin-distance", NULL, "Where strands get fewer", 0.0f,
	                                                     G_MAXFLOAT, 0.0f, rw);

	/**
	 * LrgGroomComponent:layer:
	 *
	 * Render layer override 0 .. 31, or -1 for the entity's layer.
	 *
	 * Since: 0.34
	 */
	properties[PROP_LAYER] = g_param_spec_int ("layer", NULL, "Render layer (-1 entity)", -1, 31, -1, rw);

	/**
	 * LrgGroomComponent:groom-path:
	 *
	 * A `.rgroom` file to grow the coat from, on the mesh of the entity's
	 * #LrgMeshRendererComponent, when there is no #LrgGroomComponent:coat.
	 * It grows when the component joins the entity, or on the first update
	 * after the mesh is there.  Another file replaces the coat on the next
	 * update, %NULL takes it away.
	 *
	 * Since: 0.34
	 */
	properties[PROP_GROOM_PATH] = g_param_spec_string ("groom-path", NULL, "Groom file", NULL, rw);

	/**
	 * LrgGroomComponent:tint-skin:
	 *
	 * Whether a coat grown from #LrgGroomComponent:groom-path colours the mesh
	 * under it (lrg_groom_coat_tint_skin()), which hides thin places.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TINT_SKIN] = g_param_spec_boolean ("tint-skin", NULL, "Colour the skin", FALSE, rw);

	/**
	 * LrgGroomComponent:guides:
	 *
	 * How many strands of its hair are worked out where the part `strands` is on
	 * (#LrgGroomMotion); 0 leaves it to the sway.
	 *
	 * Since: 0.45
	 */
	properties[PROP_GUIDES] = g_param_spec_uint ("guides", NULL, "Strands worked out", 0, LRG_GROOM_MOTION_MAX_GUIDES, 120, rw);

	/**
	 * LrgGroomComponent:motion-material:
	 *
	 * What those strands are made of.
	 *
	 * Since: 0.45
	 */
	properties[PROP_MOTION_MATERIAL] = g_param_spec_string ("motion-material", NULL, "What hair is made of", "human-hair", rw);

	/**
	 * LrgGroomComponent:motion-layer:
	 *
	 * The layer of the coat that swings, such as a mane; %NULL for the first of hair.
	 *
	 * Since: 0.45
	 */
	properties[PROP_MOTION_LAYER] = g_param_spec_string ("motion-layer", NULL, "The layer that swings", NULL, rw);

	/**
	 * LrgGroomComponent:motion-distance:
	 *
	 * From here on it only sways; in the last quarter of the way the one becomes the other.
	 *
	 * Since: 0.45
	 */
	properties[PROP_MOTION_DISTANCE] = g_param_spec_float ("motion-distance", NULL, "Where it stops to swing", 0.0f, G_MAXFLOAT, 8.0f, rw);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_groom_component_init (LrgGroomComponent *self)
{
	self->best = LRG_GROOM_DETAIL_CARD;
	self->card_distance = 4.0f;
	self->simple_distance = 25.0f;
	self->gusts = 0.5f;
	self->motion = 0.05f;
	self->cast_shadows = TRUE;
	self->shadow_detail = LRG_GROOM_DETAIL_SIMPLE;
	self->layer = -1;
	self->own_materials = g_ptr_array_new_with_free_func (unref_or_null);
	self->guides = 120;
	self->motion_material = g_strdup ("human-hair");
	self->motion_distance = 8.0f;
}

LrgGroomComponent *
lrg_groom_component_new (LrgGroomCoat *coat)
{
	g_return_val_if_fail (coat == NULL || LRG_IS_GROOM_COAT (coat), NULL);
	return (LrgGroomComponent *) g_object_new (LRG_TYPE_GROOM_COMPONENT, "coat", coat, NULL);
}

LrgGroomCoat *
lrg_groom_component_get_coat (LrgGroomComponent *self)
{
	g_return_val_if_fail (LRG_IS_GROOM_COMPONENT (self), NULL);
	return self->coat;
}

void
lrg_groom_component_set_coat (LrgGroomComponent *self,
                              LrgGroomCoat      *coat)
{
	g_return_if_fail (LRG_IS_GROOM_COMPONENT (self));
	g_return_if_fail (coat == NULL || LRG_IS_GROOM_COAT (coat));
	self->from_file = FALSE;
	if (!g_set_object (&self->coat, coat))
		return;
	self->patched = FALSE;
	drop_scalp (self);
	/* the guides were those of the other coat */
	lrg_groom_component_set_motion (self, NULL);
	self->motion_failed = FALSE;
	drop_models (self);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_COAT]);
}

void
lrg_groom_component_set_wind (LrgGroomComponent *self,
                              gfloat             x,
                              gfloat             y,
                              gfloat             z)
{
	g_return_if_fail (LRG_IS_GROOM_COMPONENT (self));
	g_return_if_fail (isfinite (x) && isfinite (y) && isfinite (z));
	self->wind[0] = x;
	self->wind[1] = y;
	self->wind[2] = z;
}

void
lrg_groom_component_get_wind (LrgGroomComponent *self,
                              gfloat            *out)
{
	g_return_if_fail (LRG_IS_GROOM_COMPONENT (self) && out != NULL);
	memcpy (out, self->wind, sizeof self->wind);
}

void
lrg_groom_component_get_sway (LrgGroomComponent *self,
                              gfloat            *out)
{
	g_return_if_fail (LRG_IS_GROOM_COMPONENT (self) && out != NULL);
	memcpy (out, self->sway, sizeof self->sway);
}

void
lrg_groom_component_set_water (LrgGroomComponent *self,
                               LrgCoatWater      *water)
{
	g_return_if_fail (LRG_IS_GROOM_COMPONENT (self));
	g_return_if_fail (water == NULL || LRG_IS_COAT_WATER (water));
	if (!g_set_object (&self->water, water))
		return;
	drop_scalp (self);
	drop_models (self);
	if (self->swing != NULL)
		lrg_groom_motion_set_water (self->swing, water);
}

void
lrg_groom_component_set_motion (LrgGroomComponent *self,
                                LrgGroomMotion    *motion)
{
	g_return_if_fail (LRG_IS_GROOM_COMPONENT (self));
	g_return_if_fail (motion == NULL || LRG_IS_GROOM_MOTION (motion));
	g_return_if_fail (motion == NULL || lrg_groom_motion_get_coat (motion) == self->coat);
	self->own_motion = FALSE;
	if (self->swing != NULL && self->swing != motion)
	{
		_lrg_groom_motion_set_near (self->swing, NULL, NULL);
		_lrg_groom_motion_set_watch (self->swing, NULL, NULL);
	}
	if (!g_set_object (&self->swing, motion))
		return;
	drop_numbers (&self->shifts);
	drop_numbers (&self->field);
	drop_numbers (&self->worn);
	self->moves = 1.0f;
	drop_models (self);
	if (motion != NULL && self->water != NULL)
		lrg_groom_motion_set_water (motion, self->water);
}

LrgGroomMotion *
lrg_groom_component_get_motion (LrgGroomComponent *self)
{
	g_return_val_if_fail (LRG_IS_GROOM_COMPONENT (self), NULL);
	return self->swing;
}

LrgCoatWater *
lrg_groom_component_get_water (LrgGroomComponent *self)
{
	g_return_val_if_fail (LRG_IS_GROOM_COMPONENT (self), NULL);
	return self->water;
}

gboolean
lrg_groom_component_set_patch (LrgGroomComponent *self,
                               LrgGroomCoat      *coat,
                               const gfloat      *center,
                               gfloat             radius)
{
	guint i, d;

	g_return_val_if_fail (LRG_IS_GROOM_COMPONENT (self), FALSE);
	g_return_val_if_fail (LRG_IS_GROOM_COAT (coat) && center != NULL, FALSE);
	if (self->coat == NULL || lrg_groom_coat_get_n_layers (coat) != lrg_groom_coat_get_n_layers (self->coat))
		return FALSE;
	for (i = 0; i < lrg_groom_coat_get_n_layers (coat); i++)
	{
		const GroomCoatLayer *a = _lrg_groom_coat_peek_layer (coat, i), *b = _lrg_groom_coat_peek_layer (self->coat, i);
		guint                 k;

		if (a->kind != b->kind || a->n_strands != b->n_strands || a->n_points != b->n_points || a->sides != b->sides)
			return FALSE;
		for (k = 0; k < a->n_strands; k++)
			if (a->strands[k].key != b->strands[k].key || a->strands[k].variant != b->strands[k].variant)
				return FALSE;
	}
	if (!is_live (self))
	{
		self->patched = TRUE;
		drop_models (self);
	}
	for (d = 0; d < N_DETAILS; d++)
		for (i = 0; self->live[d] != NULL && i < self->live[d]->len; i++)
		{
			GroomLive *live = (GroomLive *) g_ptr_array_index (self->live[d], i);
			gsize      bytes = 0;

			/* a detail nobody has seen yet is made from the new coat */
			if (live != NULL && _lrg_groom_live_set_coat (live, coat, center, radius, &bytes))
				self->sent += bytes;
		}
	self->from_file = FALSE;
	if (self->swing != NULL && coat != self->coat)
		lrg_groom_component_set_motion (self, NULL);
	if (g_set_object (&self->coat, coat))
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_COAT]);
	return TRUE;
}

gsize
lrg_groom_component_get_sent (LrgGroomComponent *self,
                              gsize             *whole)
{
	gsize sent, all = 0;
	guint d, i;

	g_return_val_if_fail (LRG_IS_GROOM_COMPONENT (self), 0);
	for (d = 0; d < N_DETAILS; d++)
		for (i = 0; self->live[d] != NULL && i < self->live[d]->len; i++)
			if (g_ptr_array_index (self->live[d], i) != NULL)
				all += _lrg_groom_live_get_size ((GroomLive *) g_ptr_array_index (self->live[d], i));
	if (whole != NULL)
		*whole = all;
	sent = self->sent;
	self->sent = 0;
	return sent;
}

LrgGroomDetail
lrg_groom_component_select_detail (LrgGroomComponent *self,
                                   gfloat             distance)
{
	g_return_val_if_fail (LRG_IS_GROOM_COMPONENT (self), LRG_GROOM_DETAIL_SIMPLE);
	if (distance > self->simple_distance)
		return LRG_GROOM_DETAIL_SIMPLE;
	if (distance > self->card_distance)
		return (LrgGroomDetail) MAX (self->best, LRG_GROOM_DETAIL_CARD);
	return (LrgGroomDetail) self->best;
}

void
lrg_groom_component_set_layer_material (LrgGroomComponent *self,
                                        guint              layer,
                                        LrgMaterial       *material)
{
	g_return_if_fail (LRG_IS_GROOM_COMPONENT (self));
	g_return_if_fail (material == NULL || LRG_IS_MATERIAL (material));
	g_return_if_fail (layer < 65536);
	if (layer >= self->own_materials->len)
		g_ptr_array_set_size (self->own_materials, (gint) layer + 1);
	unref_or_null (g_ptr_array_index (self->own_materials, layer));
	g_ptr_array_index (self->own_materials, layer) = material != NULL ? g_object_ref (material) : NULL;
}
