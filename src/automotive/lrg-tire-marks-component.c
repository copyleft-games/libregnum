/* lrg-tire-marks-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Before each step it looks where the wheels stood after the last one.  A tire that drags
 * lays strips of flat pieces, each between an edge across the tire and the next edge.  All
 * pieces of a vehicle are in one ring: the newest takes the place of the oldest, so the
 * memory, the buffer on the graphics chip and the one draw call have a fixed size.
 *
 * They are drawn after what is solid and multiply what is there: ground in shadow stays in
 * shadow and wet ground keeps its shine, only darker.  They write no depth.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "../core/lrg-math3d.h"
#include "../core/lrg-prewarm.h"
#include "../core/lrg-prewarmable.h"
#include "../graphics/lrg-glsl-private.h"
#include "../graphics/lrg-gpu-thread-private.h"
#include "../graphics/lrg-light-set-private.h"
#include "../physics/lrg-dynamics.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-item-shader-private.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-tire-marks-component.h"
#include "lrg-vehicle-part-private.h"
#include "lrg-vehicle-sound-private.h"

#define SIDES     2
#define TWINS     2
#define PIECE     0.2f          /* m: a new one begins after this much */
#define JUMP      2.0f          /* m in a step: it was put somewhere else */
#define LIFT      0.004f        /* m above the ground */
#define FAINTEST  0.02f         /* less than this is no mark */
#define RUBBER    1.4f          /* a locked wheel at its nominal load leaves 1 - exp (-this) */

/* As the shader reads it: two edges, each a left and a right corner. */
typedef struct
{
	gfloat from_left[3];
	gfloat from_dark;
	gfloat from_right[3];
	gfloat from_along;          /* m since the strip began */
	gfloat to_left[3];
	gfloat to_dark;
	gfloat to_right[3];
	gfloat to_along;
	gfloat born;                /* s of the component's clock */
} Piece;

typedef struct
{
	gfloat left[3];
	gfloat right[3];
	gfloat dark;
	gfloat along;
} Edge;

/* the mark that a tire is making */
typedef struct
{
	gboolean on;
	gboolean live;              /* its newest piece still grows */
	guint    slot;              /* of that piece */
	Edge     last;
	gfloat   at[3];
	gfloat   normal[3];
} Strip;

struct _LrgTireMarksComponent
{
	LrgComponent parent_instance;

	guint        max_pieces;
	gfloat       strength;
	gfloat       fade_time;
	gfloat       reach;

	Piece       *pieces;        /* a ring of max_pieces, made with the first mark */
	guint        n;             /* in use */
	guint        next;          /* the slot that comes next */
	Strip        strips[LRG_MOTOR_VEHICLE_AXLES][SIDES][TWINS];
	gfloat       was[LRG_MOTOR_VEHICLE_AXLES][SIDES][3];
	gboolean     stood[LRG_MOTOR_VEHICLE_AXLES][SIDES];
	gfloat       clock;
	gfloat       low[3];
	gfloat       high[3];

	/* on the graphics chip */
	gboolean     tried;
	gboolean     ok;
	Shader       shader;
	guint        vao;
	guint        vbo;
	guint        vbo_room;
	guint        stale_from;    /* pieces that it does not have yet: so many from this slot on */
	guint        stale_n;
};

static void lrg_tire_marks_component_prewarmable_init (LrgPrewarmableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgTireMarksComponent, lrg_tire_marks_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_PREWARMABLE, lrg_tire_marks_component_prewarmable_init))

enum
{
	PROP_0,
	PROP_STRENGTH,
	PROP_MAX_PIECES,
	PROP_FADE_TIME,
	PROP_DISTANCE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * Laying them
 * ========================================================================== */

static void
end_strips (LrgTireMarksComponent *self)
{
	memset (self->strips, 0, sizeof self->strips);
	memset (self->stood, 0, sizeof self->stood);
}

void
lrg_tire_marks_component_clear (LrgTireMarksComponent *self)
{
	guint k;

	g_return_if_fail (LRG_IS_TIRE_MARKS_COMPONENT (self));

	end_strips (self);
	self->n = self->next = 0;
	self->stale_from = self->stale_n = 0;
	for (k = 0; k < 3; k++)
	{
		self->low[k] = G_MAXFLOAT;
		self->high[k] = -G_MAXFLOAT;
	}
	g_clear_pointer (&self->pieces, g_free);
}

static void
widen (LrgTireMarksComponent *self,
       const Piece           *piece)
{
	const gfloat *corners[4] = { piece->from_left, piece->from_right, piece->to_left, piece->to_right };
	guint         i, k;

	for (i = 0; i < 4; i++)
		for (k = 0; k < 3; k++)
		{
			self->low[k] = MIN (self->low[k], corners[i][k]);
			self->high[k] = MAX (self->high[k], corners[i][k]);
		}
}

/* The slots that changed are one run of the ring, or all of it. */
static void
mark_stale (LrgTireMarksComponent *self,
            guint                  slot)
{
	guint after;

	if (self->stale_n == 0)
	{
		self->stale_from = slot;
		self->stale_n = 1;
		return;
	}
	after = (slot + self->max_pieces - self->stale_from) % self->max_pieces;
	if (after < self->stale_n)
		return;
	/* a piece that grows may lie before the run or after it */
	if (self->max_pieces - after < after)
	{
		self->stale_from = slot;
		self->stale_n = MIN (self->stale_n + self->max_pieces - after, self->max_pieces);
	}
	else
		self->stale_n = after + 1;
}

static guint
new_slot (LrgTireMarksComponent *self)
{
	const guint slot = self->next;
	guint       i, k;

	if (self->pieces == NULL)
		self->pieces = g_new0 (Piece, self->max_pieces);
	self->next = (slot + 1) % self->max_pieces;
	self->n = MIN (self->n + 1, self->max_pieces);
	if (slot == 0 && self->n == self->max_pieces)
	{
		/* once round: where the oldest were nothing is left */
		for (k = 0; k < 3; k++)
		{
			self->low[k] = G_MAXFLOAT;
			self->high[k] = -G_MAXFLOAT;
		}
		for (i = 1; i < self->n; i++)
			widen (self, &self->pieces[i]);
	}
	return slot;
}

static void
write_piece (LrgTireMarksComponent *self,
             guint                  slot,
             const Edge            *from,
             const Edge            *to)
{
	Piece *piece = &self->pieces[slot];

	memcpy (piece->from_left, from->left, sizeof piece->from_left);
	memcpy (piece->from_right, from->right, sizeof piece->from_right);
	memcpy (piece->to_left, to->left, sizeof piece->to_left);
	memcpy (piece->to_right, to->right, sizeof piece->to_right);
	piece->from_dark = from->dark;
	piece->from_along = from->along;
	piece->to_dark = to->dark;
	piece->to_along = to->along;
	piece->born = self->clock;
	widen (self, piece);
	mark_stale (self, slot);
}

/* An edge across the way of a tire: @shift m along it, @wide m wide. */
static void
make_edge (const VehicleFoot *foot,
           const gfloat      *centre,
           const gfloat      *way,
           const gfloat      *across,
           gfloat             shift,
           gfloat             wide,
           Edge              *out)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		const gfloat at = centre[k] + shift * way[k] + LIFT * foot->normal[k];

		out->left[k] = at - 0.5f * wide * across[k];
		out->right[k] = at + 0.5f * wide * across[k];
	}
}

/* How much rubber stays, 0 to 1: a guess.  What is rubbed off goes with the load and with
 * how far the tread is dragged for each metre of the way, so a locked wheel leaves the same
 * at any speed, one that is braked just well enough a faint mark, and one that spins on
 * the spot a black one. */
static gfloat
get_darkness (const VehicleFoot *foot,
              gfloat             speed)
{
	const gfloat drags = foot->slide / MAX (speed, 0.5f);
	const gfloat firm = (1.0f - foot->ground.looseness) * (1.0f - 0.85f * foot->ground.wetness);
	/* polished, as ice, takes no rubber */
	const gfloat takes = sound_ease (foot->ground.roughness / 0.2f);

	return (1.0f - expf (-RUBBER * MIN (foot->load / foot->nominal, 3.0f) * drags)) * sound_ease ((foot->slide - 0.4f) / 1.1f) * firm * takes;
}

static void
lay (LrgTireMarksComponent *self,
     Strip                 *strip,
     const VehicleFoot     *foot,
     const gfloat          *centre,
     const gfloat          *way,
     gfloat                 dark)
{
	gfloat across[3], apart[3], along = 0.0f, side = 0.0f, wide, reach, gone;
	Edge   now;
	guint  k;

	if (!(dark > FAINTEST))
	{
		strip->on = FALSE;
		return;
	}
	/* a tire that is dragged sideways is as wide as it is long */
	for (k = 0; k < 3; k++)
	{
		along += way[k] * foot->ahead[k];
		side += way[k] * foot->aside[k];
	}
	wide = fabsf (along) * foot->width + fabsf (side) * foot->length;
	reach = 0.5f * (fabsf (along) * foot->length + fabsf (side) * foot->width);
	across[0] = way[1] * foot->normal[2] - way[2] * foot->normal[1];
	across[1] = way[2] * foot->normal[0] - way[0] * foot->normal[2];
	across[2] = way[0] * foot->normal[1] - way[1] * foot->normal[0];

	if (strip->on)
	{
		gfloat bend = 0.0f;

		gone = 0.0f;
		for (k = 0; k < 3; k++)
		{
			gone += (centre[k] - strip->at[k]) * (centre[k] - strip->at[k]);
			bend += foot->normal[k] * strip->normal[k];
		}
		/* over an edge, or put somewhere else */
		if (gone > JUMP * JUMP || bend < 0.8f)
			strip->on = FALSE;
	}
	if (!strip->on)
	{
		make_edge (foot, centre, way, across, -reach, wide, &strip->last);
		strip->last.dark = dark;
		strip->last.along = 0.0f;
		strip->on = TRUE;
		strip->live = FALSE;
	}
	memcpy (strip->at, centre, sizeof strip->at);
	memcpy (strip->normal, foot->normal, sizeof strip->normal);
	make_edge (foot, centre, way, across, reach, wide, &now);
	gone = 0.0f;
	for (k = 0; k < 3; k++)
	{
		apart[k] = 0.5f * (now.left[k] + now.right[k] - strip->last.left[k] - strip->last.right[k]);
		gone += apart[k] * way[k];
	}
	/* one that turns on the spot goes over the same place again */
	if (gone < 0.01f)
		return;
	now.dark = dark;
	now.along = strip->last.along + gone;
	if (!strip->live)
	{
		strip->slot = new_slot (self);
		strip->live = TRUE;
	}
	else
		/* rubber that lies there stays */
		now.dark = MAX (dark, 0.98f * self->pieces[strip->slot].to_dark);
	write_piece (self, strip->slot, &strip->last, &now);
	if (gone >= PIECE)
	{
		strip->last = now;
		strip->live = FALSE;
	}
}

static void
lrg_tire_marks_component_fixed_update (LrgComponent *component,
                                       gfloat        dt)
{
	LrgTireMarksComponent *self = LRG_TIRE_MARKS_COMPONENT (component);
	LrgMotorVehicle       *vehicle = _lrg_vehicle_part_find (component, NULL);
	LrgWorld3D            *world = lrg_component_get_world3d (component);
	LrgDynamicsWorld      *physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;
	LrgMotorVehicleSpec    spec;
	guint                  axle, side, twin, k;

	if (dt > 0.0f)
		self->clock += dt;
	if (vehicle == NULL || physics == NULL || !(dt > 0.0f))
	{
		end_strips (self);
		return;
	}
	lrg_motor_vehicle_get_spec (vehicle, &spec);
	for (axle = 0; axle < spec.n_axles; axle++)
		for (side = 0; side < SIDES; side++)
		{
			Strip              *strips = self->strips[axle][side];
			gfloat             *was = self->was[axle][side];
			VehicleFoot         foot;
			LrgDynamicsBodyKind kind;
			gfloat              way[3], speed = 0.0f, up = 0.0f, dark;

			/* on what moves the marks would stay behind */
			if (!_lrg_vehicle_part_get_foot (vehicle, &spec, axle, side, &foot) ||
			    !lrg_dynamics_world_get_body_kind (physics, foot.body, &kind, NULL) || kind != LRG_DYNAMICS_BODY_STATIC)
			{
				strips[0].on = strips[1].on = FALSE;
				self->stood[axle][side] = FALSE;
				continue;
			}
			/* where it goes, along the ground */
			for (k = 0; k < 3; k++)
			{
				way[k] = self->stood[axle][side] ? (foot.at[k] - was[k]) / dt : 0.0f;
				up += way[k] * foot.normal[k];
			}
			for (k = 0; k < 3; k++)
			{
				way[k] -= up * foot.normal[k];
				speed += way[k] * way[k];
				was[k] = foot.at[k];
			}
			self->stood[axle][side] = TRUE;
			speed = sqrtf (speed);
			/* one that spins on the spot goes where it points */
			for (k = 0; k < 3; k++)
				way[k] = speed > 0.5f ? way[k] / speed : foot.ahead[k];
			dark = get_darkness (&foot, speed);
			for (twin = 0; twin < TWINS; twin++)
			{
				const gfloat beside = foot.twin > 0.0f ? (twin == 0 ? -0.5f : 0.5f) * foot.twin : 0.0f;
				gfloat       centre[3];

				if (twin > 0 && !(foot.twin > 0.0f))
					break;
				for (k = 0; k < 3; k++)
					centre[k] = foot.at[k] + beside * foot.aside[k];
				lay (self, &strips[twin], &foot, centre, way, dark);
			}
		}
}

/* ==========================================================================
 * How they look
 * ========================================================================== */

static const gchar marks_vs[] =
	LRG_GLSL_HEADER
	"layout(location = 0) in vec4 fromLeft;\n"
	"layout(location = 1) in vec4 fromRight;\n"
	"layout(location = 2) in vec4 toLeft;\n"
	"layout(location = 3) in vec4 toRight;\n"
	"layout(location = 4) in float born;\n"
	"uniform mat4 view;\n"
	"uniform mat4 projection;\n"
	"uniform vec4 ring;\n"                      /* the slot that comes next, slots, pieces, how dark */
	"uniform vec4 ages;\n"                      /* now, s that they last or 0, m that one sees them */
	"out vec3 world;\n"
	"out vec3 place;\n"                         /* 0 to 1 across, m across, m along */
	"out float dark;\n"
	"void main() {\n"
	"    int k = gl_VertexID;\n"
	"    bool right = k == 1 || k == 2 || k == 4;\n"
	"    bool end = k == 2 || k == 4 || k == 5;\n"
	"    world = end ? (right ? toRight.xyz : toLeft.xyz) : (right ? fromRight.xyz : fromLeft.xyz);\n"
	"    float wide = end ? distance(toLeft.xyz, toRight.xyz) : distance(fromLeft.xyz, fromRight.xyz);\n"
	"    place = vec3(right ? 1.0 : 0.0, right ? wide : 0.0, end ? toRight.w : fromRight.w);\n"
	"    dark = end ? toLeft.w : fromLeft.w;\n"
	/* the oldest fifth fades before new ones take its place */
	"    float age = mod(ring.x - 1.0 - float(gl_InstanceID) + ring.y, ring.y);\n"
	"    dark *= ring.w * (1.0 - smoothstep(0.8, 1.0, age / ring.y));\n"
	"    if (ages.y > 0.0) dark *= 1.0 - smoothstep(0.7, 1.0, (ages.x - born) / ages.y);\n"
	"    vec4 seen = view * vec4(world, 1.0);\n"
	"    dark *= 1.0 - smoothstep(0.8, 1.0, length(seen.xyz) / ages.z);\n"
	/* a little nearer to the eye, so that ground and mark do not fight for a pixel; it stays
	 * at its place in the picture */
	"    bool flat_view = projection[3][3] > 0.5;\n"
	"    if (!flat_view) seen.xyz *= 0.9985;\n"
	"    gl_Position = projection * seen;\n"
	"    if (flat_view) gl_Position.z -= 2e-5;\n"
	"}\n";

static const gchar marks_fs[] =
	LRG_GLSL_HEADER
	LRG_FOG_GLSL
	"in vec3 world;\n"
	"in vec3 place;\n"
	"in float dark;\n"
	"uniform float linearOut;\n"
	"out vec4 finalColor;\n"
	"float hash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }\n"
	"float noise(vec2 p) {\n"
	"    vec2 i = floor(p);\n"
	"    vec2 f = fract(p);\n"
	"    f = f * f * (3.0 - 2.0 * f);\n"
	"    return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y);\n"
	"}\n"
	"void main() {\n"
	"    if (dark < 0.004) discard;\n"
	/* streaks along the way from the blocks of the tread, and the grain of the ground;
	 * what is finer than a pixel is its mean */
	"    float pixel = max(length(vec2(dFdx(place.y), dFdy(place.y))), 1e-5);\n"
	"    float ahead = max(length(vec2(dFdx(place.z), dFdy(place.z))), 1e-5);\n"
	"    float streaks = mix(noise(vec2(place.y * 95.0, place.z * 0.8)), 0.5, smoothstep(0.004, 0.012, pixel));\n"
	"    float grain = mix(noise(world.xz * 160.0), 0.5, smoothstep(0.002, 0.007, max(pixel, ahead)));\n"
	/* a little darker at the shoulders, and no hard edge */
	"    float edge = min(place.x, 1.0 - place.x);\n"
	"    float soft = max(0.05, fwidth(place.x));\n"
	"    float shape = smoothstep(0.0, soft, edge) * (1.0 + 0.25 * (1.0 - smoothstep(0.08, 0.3, edge)));\n"
	"    float a = clamp(dark * shape * (0.55 + 0.6 * streaks + 0.3 * grain), 0.0, 0.96);\n"
	/* fog lies before it as before the ground */
	"    a *= 1.0 - lrg_fog_amount(world);\n"
	"    float left = linearOut > 0.5 ? 1.0 - a : pow(1.0 - a, 1.0 / 2.2);\n"
	"    finalColor = vec4(vec3(left), 1.0);\n"
	"}\n";

static gboolean
ensure_shader (LrgTireMarksComponent *self)
{
	if (self->tried)
		return self->ok;
	if (!IsWindowReady ())
		return FALSE;
	self->tried = TRUE;
	self->shader = lrg_glsl_load_shader (marks_vs, marks_fs);
	self->ok = self->shader.id != rlGetShaderIdDefault ();
	if (!self->ok)
		g_warning ("tire-marks3d: its shader did not compile");
	self->vao = rlLoadVertexArray ();
	return self->ok;
}

static void
release (LrgTireMarksComponent *self)
{
	if (self->tried && IsWindowReady ())
	{
		if (self->ok)
			UnloadShader (self->shader);
		rlUnloadVertexArray (self->vao);
		if (self->vbo != 0)
			rlUnloadVertexBuffer (self->vbo);
	}
	self->tried = self->ok = FALSE;
	self->vao = self->vbo = self->vbo_room = 0;
}

static gboolean
lrg_tire_marks_component_prewarm (LrgPrewarmable *prewarmable)
{
	return ensure_shader (LRG_TIRE_MARKS_COMPONENT (prewarmable));
}

static void
lrg_tire_marks_component_prewarmable_init (LrgPrewarmableInterface *iface)
{
	iface->prewarm = lrg_tire_marks_component_prewarm;
}

/* Only what changed goes over: a few pieces for each picture. */
static void
send (LrgTireMarksComponent *self)
{
	if (self->vbo_room != self->max_pieces)
	{
		if (self->vbo != 0)
			rlUnloadVertexBuffer (self->vbo);
		self->vbo_room = self->max_pieces;
		self->vbo = rlLoadVertexBuffer (self->pieces, (gint) (self->vbo_room * sizeof (Piece)), TRUE);
	}
	else if (self->stale_n > 0)
	{
		const guint first = MIN (self->stale_n, self->max_pieces - self->stale_from);

		rlUpdateVertexBuffer (self->vbo, self->pieces + self->stale_from, (gint) (first * sizeof (Piece)), (gint) (self->stale_from * sizeof (Piece)));
		if (self->stale_n > first)
			rlUpdateVertexBuffer (self->vbo, self->pieces, (gint) ((self->stale_n - first) * sizeof (Piece)), 0);
	}
	self->stale_n = 0;
}

static void
draw_marks (const LrgRenderItem *item,
            LrgRenderCategory    category,
            gpointer             pass_data)
{
	LrgTireMarksComponent  *self = item->user_data;
	LrgWorld3DRenderer     *renderer = LRG_IS_WORLD3D_RENDERER (pass_data) ? LRG_WORLD3D_RENDERER (pass_data) : NULL;
	LrgLightSet            *lights;
	LrgLightSetFogLocations fog;
	Shader                  other;
	gfloat                  ring[4], ages[4], linear;
	guint                   i;

	/* only into the picture itself: shadow maps, the depth before it and the views for
	 * looking into it do without */
	if (renderer == NULL || category != LRG_RENDER_CATEGORY_CUTOUT || self->n == 0 ||
	    _lrg_world3d_renderer_get_item_pass (renderer) != LRG_WORLD3D_RENDER_PASS_CUTOUT ||
	    !_lrg_world3d_renderer_get_item_shader (renderer, &other) || !ensure_shader (self))
		return;
	lights = lrg_world3d_renderer_get_light_set (renderer);
	linear = lights != NULL && lrg_light_set_get_output_linear (lights) ? 1.0f : 0.0f;
	ring[0] = (gfloat) self->next;
	ring[1] = (gfloat) self->max_pieces;
	ring[2] = (gfloat) self->n;
	ring[3] = self->strength;
	ages[0] = self->clock;
	ages[1] = self->fade_time;
	ages[2] = self->reach;
	ages[3] = 0.0f;

	rlDrawRenderBatchActive ();
	rlEnableVertexArray (self->vao);
	send (self);
	rlEnableVertexBuffer (self->vbo);
	for (i = 0; i < 5; i++)
	{
		rlSetVertexAttribute (i, i < 4 ? 4 : 1, RL_FLOAT, FALSE, sizeof (Piece), (gint) i * 16);
		rlEnableVertexAttribute (i);
		rlSetVertexAttributeDivisor (i, 1);
	}
	rlDisableVertexBuffer ();
	/* what is there times this */
	rlSetBlendFactors (0, 0x0300, 0x8006);
	rlSetBlendMode (RL_BLEND_CUSTOM);
	rlEnableShader (self->shader.id);
	rlSetUniformMatrix (GetShaderLocation (self->shader, "view"), rlGetMatrixModelview ());
	rlSetUniformMatrix (GetShaderLocation (self->shader, "projection"), rlGetMatrixProjection ());
	SetShaderValue (self->shader, GetShaderLocation (self->shader, "ring"), ring, SHADER_UNIFORM_VEC4);
	SetShaderValue (self->shader, GetShaderLocation (self->shader, "ages"), ages, SHADER_UNIFORM_VEC4);
	SetShaderValue (self->shader, GetShaderLocation (self->shader, "linearOut"), &linear, SHADER_UNIFORM_FLOAT);
	lrg_light_set_fog_locations (self->shader, &fog);
	lrg_light_set_upload_fog (lights, self->shader, &fog);
	rlEnableShader (self->shader.id);
	rlEnableDepthTest ();
	rlDisableDepthMask ();
	rlDisableBackfaceCulling ();
	rlEnableVertexArray (self->vao);
	rlDrawVertexArrayInstanced (0, 6, (gint) self->n);
	rlDisableVertexArray ();
	rlEnableBackfaceCulling ();
	rlEnableDepthMask ();
	rlDisableShader ();
	rlSetBlendMode (RL_BLEND_ALPHA);
}

static void
lrg_tire_marks_component_collect_render (LrgComponent  *component,
                                         LrgRenderList *list)
{
	LrgTireMarksComponent *self = LRG_TIRE_MARKS_COMPONENT (component);
	LrgEntity3D           *entity = lrg_component_get_entity (component);
	LrgBoundingBox3D       box;
	LrgRenderItem          item;

	if (entity == NULL || self->n == 0 || !(self->strength > 0.0f))
		return;
	lrg_render_item_init_for_entity (&item, entity, component);
	lrg_math3d_identity (item.world_matrix);
	box.min.x = self->low[0];
	box.min.y = self->low[1];
	box.min.z = self->low[2];
	box.max.x = self->high[0];
	box.max.y = self->high[1];
	box.max.z = self->high[2];
	item.kind = LRG_RENDER_ITEM_CUSTOM;
	item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_CUTOUT | LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED);
	/* after all that is cut out: grass may stand on it */
	item.sort_key = G_MAXUINT64;
	lrg_render_item_set_local_bounds (&item, &box);
	if (!lrg_render_list_accepts (list, &item))
		return;
	item.draw_func = draw_marks;
	item.user_data = g_object_ref (self);
	item.user_data_destroy = g_object_unref;
	lrg_render_list_add (list, &item);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_tire_marks_component_world_exited (LrgComponent *component,
                                       LrgWorld3D   *world)
{
	(void) world;
	lrg_tire_marks_component_clear (LRG_TIRE_MARKS_COMPONENT (component));
}

static void
lrg_tire_marks_component_finalize (GObject *object)
{
	LrgTireMarksComponent *self = LRG_TIRE_MARKS_COMPONENT (object);

	release (self);
	g_free (self->pieces);
	G_OBJECT_CLASS (lrg_tire_marks_component_parent_class)->finalize (object);
}

static void
lrg_tire_marks_component_get_property (GObject    *object,
                                       guint       prop_id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	LrgTireMarksComponent *self = LRG_TIRE_MARKS_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_STRENGTH:
		g_value_set_float (value, self->strength);
		break;
	case PROP_MAX_PIECES:
		g_value_set_uint (value, self->max_pieces);
		break;
	case PROP_FADE_TIME:
		g_value_set_float (value, self->fade_time);
		break;
	case PROP_DISTANCE:
		g_value_set_float (value, self->reach);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_tire_marks_component_set_property (GObject      *object,
                                       guint         prop_id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgTireMarksComponent *self = LRG_TIRE_MARKS_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_STRENGTH:
		self->strength = g_value_get_float (value);
		break;
	case PROP_MAX_PIECES:
		if (g_value_get_uint (value) == self->max_pieces)
			break;
		/* the ring is another one: it begins empty */
		lrg_tire_marks_component_clear (self);
		self->max_pieces = g_value_get_uint (value);
		break;
	case PROP_FADE_TIME:
		self->fade_time = g_value_get_float (value);
		break;
	case PROP_DISTANCE:
		self->reach = g_value_get_float (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_tire_marks_component_class_init (LrgTireMarksComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_tire_marks_component_finalize;
	object_class->get_property = lrg_tire_marks_component_get_property;
	object_class->set_property = lrg_tire_marks_component_set_property;
	component_class->fixed_update = lrg_tire_marks_component_fixed_update;
	component_class->collect_render = lrg_tire_marks_component_collect_render;
	component_class->world_exited = lrg_tire_marks_component_world_exited;

	/**
	 * LrgTireMarksComponent:strength:
	 *
	 * How dark the darkest mark is: 1 is black, 0 draws none.
	 *
	 * Since: 0.46
	 */
	properties[PROP_STRENGTH] = g_param_spec_float ("strength", NULL, "How dark the darkest mark is, 1: black", 0.0f, 1.0f, 0.75f, rw);
	/**
	 * LrgTireMarksComponent:max-pieces:
	 *
	 * The most pieces that all marks of the vehicle have together. A piece is 0.2 m long,
	 * or as long as the way of one step when that is more. The oldest go first, and the
	 * last fifth of them fades. Setting it takes away what is there.
	 *
	 * Since: 0.46
	 */
	properties[PROP_MAX_PIECES] = g_param_spec_uint ("max-pieces", NULL, "The most pieces of 0.2 m or more that its marks have together", 64, 65536, 4096, rw);
	/**
	 * LrgTireMarksComponent:fade-time:
	 *
	 * Seconds until a mark is gone; 0: it stays until there are too many.
	 *
	 * Since: 0.46
	 */
	properties[PROP_FADE_TIME] = g_param_spec_float ("fade-time", NULL, "Seconds until a mark is gone, 0: it stays", 0.0f, 86400.0f, 0.0f, rw);
	/**
	 * LrgTireMarksComponent:distance:
	 *
	 * m from the eye from which on marks are not drawn.
	 *
	 * Since: 0.46
	 */
	properties[PROP_DISTANCE] = g_param_spec_float ("distance", NULL, "Metres from the eye at which they are gone", 1.0f, 10000.0f, 300.0f, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_tire_marks_component_init (LrgTireMarksComponent *self)
{
	self->strength = 0.75f;
	self->max_pieces = 4096;
	self->reach = 300.0f;
	lrg_tire_marks_component_clear (self);
	lrg_prewarm_track (LRG_PREWARMABLE (self));
}

LrgTireMarksComponent *
lrg_tire_marks_component_new (void)
{
	return g_object_new (LRG_TYPE_TIRE_MARKS_COMPONENT, NULL);
}

guint
lrg_tire_marks_component_get_n_pieces (LrgTireMarksComponent *self)
{
	g_return_val_if_fail (LRG_IS_TIRE_MARKS_COMPONENT (self), 0);

	return self->n;
}

gboolean
lrg_tire_marks_component_get_piece (LrgTireMarksComponent *self,
                                    guint                  index,
                                    gfloat                *corners,
                                    gfloat                *darkness)
{
	const Piece *piece;

	g_return_val_if_fail (LRG_IS_TIRE_MARKS_COMPONENT (self), FALSE);

	if (index >= self->n)
		return FALSE;
	piece = &self->pieces[(self->next + self->max_pieces - 1 - index) % self->max_pieces];
	if (corners != NULL)
	{
		memcpy (corners, piece->from_left, sizeof piece->from_left);
		memcpy (corners + 3, piece->from_right, sizeof piece->from_right);
		memcpy (corners + 6, piece->to_left, sizeof piece->to_left);
		memcpy (corners + 9, piece->to_right, sizeof piece->to_right);
	}
	if (darkness != NULL)
		*darkness = piece->to_dark;
	return TRUE;
}
