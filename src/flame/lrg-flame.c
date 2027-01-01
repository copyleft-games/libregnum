/* lrg-flame.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A step of LrgFlame, as compute programs:
 *
 *   carry    velocity and gas go along with the flow, there and half of the error back
 *            (MacCormack), held to what is round the place they come from
 *   react    burners give fuel; fuel and air burn at the rate at which eddies mix them; heat,
 *            soot, what shines away; and how much the gas swells by all that
 *   push     hot gas is lifted, the wind changes, eddies that the cells smear are kept up
 *   press    the pressure that lets out of each cell what swells in it and no more: some
 *            multigrid cycles from that of the step before
 *
 * Fuel counts in air that it takes: 1 kg of gas with 1 of it burns with all its air.  The
 * outermost cells are the air outside, whose pressure is even.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-flame-private.h"

#define AIR_HEAT  (3.0e6)      /* J that 1 kg of air gives as something burns in it (Huggett: 13.1 MJ for 1 kg of oxygen) */
#define AIR_CP    (1150.0)     /* J/(kg K), of hot gas in the mean */
#define AIR_DENSE (1.2)        /* kg/m3 */
#define MOST_CELLS 192

enum
{
	P_FACES,
	P_COARSER,
	P_CARRY_V,
	P_BACK_V,
	P_CARRY_S,
	P_BACK_S,
	P_REACT,
	P_CURL,
	P_PUSH,
	P_OUTFLOW,
	P_SMOOTH,
	P_RESTRICT,
	P_PROLONG,
	P_CORRECT,
	P_LAYERS,
	P_READ,
	P_SHIFT,
	P_CLEAR,
	N_PROGRAMS
};

G_DEFINE_FINAL_TYPE (LrgFlame, lrg_flame, G_TYPE_OBJECT)

GType
lrg_flame_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_FLAME_KIND_WOOD, "LRG_FLAME_KIND_WOOD", "wood" },
			{ LRG_FLAME_KIND_DAMP_WOOD, "LRG_FLAME_KIND_DAMP_WOOD", "damp-wood" },
			{ LRG_FLAME_KIND_GAS, "LRG_FLAME_KIND_GAS", "gas" },
			{ LRG_FLAME_KIND_METHANE, "LRG_FLAME_KIND_METHANE", "methane" },
			{ LRG_FLAME_KIND_ALCOHOL, "LRG_FLAME_KIND_ALCOHOL", "alcohol" },
			{ LRG_FLAME_KIND_PETROL, "LRG_FLAME_KIND_PETROL", "petrol" },
			{ LRG_FLAME_KIND_OIL, "LRG_FLAME_KIND_OIL", "oil" },
			{ LRG_FLAME_KIND_RUBBER, "LRG_FLAME_KIND_RUBBER", "rubber" },
			{ LRG_FLAME_KIND_PLASTIC, "LRG_FLAME_KIND_PLASTIC", "plastic" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgFlameKind", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

void
lrg_flame_fuel_init (LrgFlameFuel *self,
                     LrgFlameKind  kind)
{
	/* heat of burning and smoke of each kg: SFPE Handbook, Tewarson's tables, rounded (quoted);
	 * how much glows is a guess after the look of such fires */
	static const LrgFlameFuel known[] = {
		{ 1.30e7, 0.015, 1.0, { 0.0f, 0.0f, 0.0f }, { 0.50f, 0.50f, 0.52f }, 0.0 },
		{ 1.00e7, 0.060, 0.8, { 0.0f, 0.0f, 0.0f }, { 0.86f, 0.86f, 0.88f }, 0.0 },
		{ 4.60e7, 0.024, 0.45, { 0.0f, 0.0f, 0.0f }, { 0.20f, 0.20f, 0.20f }, 0.0 },
		{ 5.00e7, 0.002, 0.25, { 0.0f, 0.0f, 0.0f }, { 0.30f, 0.30f, 0.30f }, 0.0 },
		{ 2.68e7, 0.001, 0.04, { 0.0f, 0.0f, 0.0f }, { 0.40f, 0.40f, 0.40f }, 0.0 },
		{ 4.37e7, 0.037, 1.3, { 0.0f, 0.0f, 0.0f }, { 0.10f, 0.10f, 0.10f }, 0.0 },
		{ 4.27e7, 0.090, 1.6, { 0.0f, 0.0f, 0.0f }, { 0.05f, 0.05f, 0.05f }, 0.0 },
		{ 3.20e7, 0.170, 1.6, { 0.0f, 0.0f, 0.0f }, { 0.035f, 0.035f, 0.035f }, 0.0 },
		{ 2.80e7, 0.130, 1.5, { 0.0f, 0.0f, 0.0f }, { 0.06f, 0.06f, 0.06f }, 0.0 },
	};

	g_return_if_fail (self != NULL);
	*self = known[CLAMP ((gint) kind, 0, (gint) G_N_ELEMENTS (known) - 1)];
}

void
lrg_flame_fuel_init_smoke (LrgFlameFuel *self,
                           const gfloat *color,
                           gdouble       share)
{
	guint k;

	g_return_if_fail (self != NULL && color != NULL);
	memset (self, 0, sizeof *self);
	self->smoke = isfinite (share) ? CLAMP (share, 0.0, 0.5) : 0.0;
	for (k = 0; k < 3; k++)
		self->smoke_color[k] = isfinite (color[k]) ? CLAMP (color[k], 0.0f, 1.0f) : 0.5f;
}

/* Whether @substance is of the class @name, or that below it. */
static gboolean
is_a (LrgSubstance *substance,
      const gchar  *name)
{
	const gchar * const *line = lrg_substance_get_lineage (substance);

	return line != NULL && g_strv_contains (line, name);
}

gboolean
lrg_flame_fuel_init_from_substance (LrgFlameFuel *self,
                                    LrgSubstance *substance,
                                    gdouble       moisture,
                                    LrgFlameKind *out_kind)
{
	LrgFlameKind kind = LRG_FLAME_KIND_WOOD;
	gdouble      heat, soot, white;
	gfloat       color[4];
	guint        k;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (LRG_IS_SUBSTANCE (substance), FALSE);
	heat = lrg_substance_ask (substance, "burning-heat", NAN, NAN, NAN);
	moisture = isfinite (moisture) ? CLAMP (moisture, 0.0, 3.0) : 0.0;
	if (is_a (substance, "rubber"))
		kind = LRG_FLAME_KIND_RUBBER;
	else if (is_a (substance, "plastic") || is_a (substance, "composite"))
		kind = LRG_FLAME_KIND_PLASTIC;
	else if (heat > 3e7)
		kind = LRG_FLAME_KIND_OIL;      /* fat, wax, bitumen */
	else if (moisture > 0.2)
		kind = LRG_FLAME_KIND_DAMP_WOOD;
	if (out_kind != NULL)
		*out_kind = kind;
	lrg_flame_fuel_init (self, kind);
	if (!(heat > 1e5))
		return FALSE;

	/* the same rule as LrgHeating has for what does not say its soot */
	soot = lrg_substance_ask (substance, "soot-share", NAN, NAN, NAN);
	if (!isfinite (soot))
		soot = 0.015 + 0.045 * CLAMP ((heat - 17e6) / 27e6, 0.0, 1.0);
	soot = CLAMP (soot, 0.0, 0.3);
	/* What glows in a flame is its soot before that burns.  A curve through the kinds above
	 * that burn as one stuff, alcohol to rubber: a guess, as they are. */
	self->glow = 1.65 * (1.0 - exp (-soot / 0.016));
	/* water boils off with 2.6 MJ/kg and goes along with the gas; part of it turns to mist
	 * where the smoke cools (that part is a guess) */
	self->heat = MAX (heat - 2.6e6 * moisture, 0.25 * heat);
	self->smoke = soot + 0.12 * MIN (moisture, 1.0);
	white = (self->smoke - soot) / MAX (self->smoke, 1e-6);
	if (lrg_substance_get_color (substance, lrg_substance_property_find ("smoke-color"), color))
		for (k = 0; k < 3; k++)
			self->smoke_color[k] = color[k] * color[k];     /* near enough to linear */
	/* the more soot there is, the blacker the smoke is, whatever its class says */
	for (k = 0; k < 3; k++)
	{
		const gdouble dark = self->smoke_color[k] + (0.035 - self->smoke_color[k]) * CLAMP ((soot - 0.03) / 0.09, 0.0, 1.0);

		self->smoke_color[k] = (gfloat) (dark + white * (0.86 - dark));
	}
	return TRUE;
}

/* ==========================================================================
 * Programs
 * ========================================================================== */

#define HEAD \
	"layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n" \
	"uniform ivec3 u_n;\n" \
	"uniform float u_h;\n" \
	"uniform float u_dt;\n" \
	"const ivec3 AX[3] = ivec3[3] (ivec3 (1, 0, 0), ivec3 (0, 1, 0), ivec3 (0, 0, 1));\n" \
	"bool ring (ivec3 c) { return any (equal (c, ivec3 (0))) || any (equal (c, u_n - 1)); }\n"
#define CELL \
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n" \
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
#define V_MAP "layout(binding = 0) uniform highp sampler3D u_v;\n"
#define W_MAP "layout(binding = 1) uniform highp sampler3D u_w;\n"
#define S_MAP "layout(binding = 2) uniform highp sampler3D u_s;\n"
#define R_MAP "layout(binding = 3) uniform highp sampler3D u_r;\n"
#define G_MAP "layout(binding = 4) uniform highp sampler3D u_g;\n"
#define K_MAP "layout(binding = 5) uniform highp sampler3D u_solid;\n"
#define OUT16 "layout(rgba16f, binding = 0) writeonly uniform highp image3D o_a;\n"
#define OUT16B "layout(rgba16f, binding = 1) writeonly uniform highp image3D o_b;\n"
/* the flow at @p, in cells: each part of it lies on the lower faces across its axis */
#define FLOW \
	"vec3 flow (vec3 p) {\n" \
	"	vec3 n = vec3 (u_n);\n" \
	"	return vec3 (texture (u_v, (p + vec3 (0.5, 0.0, 0.0)) / n).x, texture (u_v, (p + vec3 (0.0, 0.5, 0.0)) / n).y,\n" \
	"	             texture (u_v, (p + vec3 (0.0, 0.0, 0.5)) / n).z);\n" \
	"}\n" \
	"vec3 follow (vec3 p, float t) { return p - t / u_h * flow (p - 0.5 * t / u_h * flow (p)); }\n"
#define BURNERS \
	"struct Burner { vec4 at; vec4 v; vec4 give; };\n" \
	"layout(std430, binding = 7) readonly buffer BL { Burner burners[]; };\n" \
	"uniform int u_burners;\n"

#define AT "int at (ivec3 c) { return c.x + u_n.x * (c.y + u_n.y * c.z); }\n"
#define M_OUT "layout(std430, binding = 2) buffer BM { vec4 M[]; };\n"

/* What is carried is by the volume: density against that of the air, and with it fuel, air left
 * and soot.  Between hot and cold that gives what they are when they mix; the mean of two
 * temperatures would make heat out of nothing.  open_ () gives kelvin over the air and the
 * others by the weight of the gas. */
#define BY_WEIGHT \
	"vec4 open_ (vec4 s) { float d = clamp (s.x, 0.11, 1.3); return vec4 (293.15 / d - 293.15, s.yzw / d); }\n" \
	"vec4 close_ (vec4 s) { float d = 293.15 / (293.15 + s.x); return vec4 (d, s.yzw * d); }\n"
#define WARM "float warm_ (ivec3 c) { return 293.15 / clamp (texelFetch (u_s, c, 0).x, 0.11, 1.3) - 293.15; }\n"

/* How easily the gas between two cells is pushed: the lighter, the more. */
#define LIGHT "float light_ (ivec3 a, ivec3 b) { return 2.0 / clamp (texelFetch (u_s, a, 0).x + texelFetch (u_s, b, 0).x, 0.22, 2.0); }\n"

/* The faces of level 0.  The ring is outside: what leads there goes into w, but for the
 * floor, which is closed. */
static const gchar *faces_source =
	HEAD AT K_MAP S_MAP LIGHT M_OUT
	"bool shut (ivec3 c) { return c.y <= 0 || texelFetch (u_solid, c, 0).x > 0.5; }\n"
	"void main () {\n" CELL
	"	vec4 m = vec4 (0.0);\n"
	"	if (!ring (c) && !shut (c))\n"
	"		for (int k = 0; k < 3; k++) {\n"
	"			ivec3 a = c + AX[k], b = c - AX[k];\n"
	"			if (ring (a)) m.w += light_ (c, a); else if (!shut (a)) m[k] = light_ (c, a);\n"
	"			if (ring (b) && b.y > 0) m.w += light_ (c, b);\n"
	"		}\n"
	"	M[at (c)] = m;\n"
	"}\n";

/* A cell of the next level: of what its faces let through three quarters.  Half is what twice
 * the way between them says, and then what a level puts right is twice what it is asked for:
 * cycle by cycle that grows. */
static const gchar *coarser_source =
	HEAD M_OUT
	"uniform ivec3 u_fine;\n"
	"uniform int u_from;\n"
	"uniform int u_to;\n"
	"vec4 fine (ivec3 c) { return any (greaterThanEqual (c, u_fine)) ? vec4 (0.0) : M[u_from + c.x + u_fine.x * (c.y + u_fine.y * c.z)]; }\n"
	"void main () {\n" CELL
	"	vec4 m = vec4 (0.0);\n"
	"	for (int j = 0; j < 8; j++) {\n"
	"		ivec3 o = ivec3 (j & 1, (j >> 1) & 1, j >> 2);\n"
	"		vec4 f = fine (2 * c + o);\n"
	"		for (int k = 0; k < 3; k++) if (o[k] == 1) m[k] += 0.75 * f[k];\n"
	"		m.w += 0.75 * f.w;\n"
	"	}\n"
	"	M[u_to + c.x + u_n.x * (c.y + u_n.y * c.z)] = m;\n"
	"}\n";

static const gchar *carry_v_source =
	HEAD V_MAP OUT16 FLOW
	"void main () {\n" CELL
	"	vec3 v, n = vec3 (u_n);\n"
	"	for (int k = 0; k < 3; k++) {\n"
	"		vec3 e = 0.5 * vec3 (AX[k]);\n"
	"		vec3 p = follow (vec3 (c) + 0.5 - e, u_dt);\n"
	"		v[k] = texture (u_v, (p + e) / n)[k];\n"
	"	}\n"
	"	imageStore (o_a, c, vec4 (v, 0.0));\n"
	"}\n";

/* The least and the most of the eight that @p lies between. */
#define HOLD \
	"vec4 hold (highp sampler3D map, vec3 p, vec4 value) {\n" \
	"	ivec3 b = clamp (ivec3 (floor (p - 0.5)), ivec3 (0), u_n - 2);\n" \
	"	vec4 lo = vec4 (1e9), hi = vec4 (-1e9);\n" \
	"	for (int j = 0; j < 8; j++) {\n" \
	"		vec4 f = texelFetch (map, b + ivec3 (j & 1, (j >> 1) & 1, j >> 2), 0);\n" \
	"		lo = min (lo, f); hi = max (hi, f);\n" \
	"	}\n" \
	"	return clamp (value, lo, hi);\n" \
	"}\n"

static const gchar *back_v_source =
	HEAD V_MAP W_MAP OUT16 FLOW HOLD
	"void main () {\n" CELL
	"	vec3 v, n = vec3 (u_n);\n"
	"	vec4 old = texelFetch (u_v, c, 0), there = texelFetch (u_w, c, 0);\n"
	"	for (int k = 0; k < 3; k++) {\n"
	"		vec3 e = 0.5 * vec3 (AX[k]), q = vec3 (c) + 0.5 - e;\n"
	"		float back = texture (u_w, (follow (q, -u_dt) + e) / n)[k];\n"
	"		v[k] = hold (u_v, follow (q, u_dt) + e, vec4 (there[k] + 0.5 * (old[k] - back)))[k];\n"
	"	}\n"
	"	imageStore (o_a, c, vec4 (v, 0.0));\n"
	"}\n";

static const gchar *carry_s_source =
	HEAD V_MAP S_MAP OUT16 FLOW
	"void main () {\n" CELL
	"	imageStore (o_a, c, texture (u_s, follow (vec3 (c) + 0.5, u_dt) / vec3 (u_n)));\n"
	"}\n";

/* Of gas: density, and by the weight of it what is in it.  Each by itself would let soot of one
 * cell meet the density of another, and corners get richer without end. */
#define HOLD_GAS \
	"vec4 hold_gas (highp sampler3D map, vec3 p, vec4 value) {\n" \
	"	ivec3 b = clamp (ivec3 (floor (p - 0.5)), ivec3 (0), u_n - 2);\n" \
	"	vec4 lo = vec4 (1e9), hi = vec4 (-1e9);\n" \
	"	for (int j = 0; j < 8; j++) {\n" \
	"		vec4 f = texelFetch (map, b + ivec3 (j & 1, (j >> 1) & 1, j >> 2), 0);\n" \
	"		f.x = max (f.x, 0.11);\n" \
	"		f.yzw /= f.x;\n" \
	"		lo = min (lo, f); hi = max (hi, f);\n" \
	"	}\n" \
	"	value.x = clamp (value.x, lo.x, hi.x);\n" \
	"	return vec4 (value.x, clamp (value.yzw, lo.yzw * value.x, hi.yzw * value.x));\n" \
	"}\n"

static const gchar *back_s_source =
	HEAD V_MAP S_MAP R_MAP OUT16 FLOW HOLD_GAS
	"void main () {\n" CELL
	"	vec3 p = vec3 (c) + 0.5;\n"
	"	vec4 back = texture (u_r, follow (p, -u_dt) / vec3 (u_n));\n"
	"	vec4 value = texelFetch (u_r, c, 0) + 0.5 * (texelFetch (u_s, c, 0) - back);\n"
	"	imageStore (o_a, c, hold_gas (u_s, follow (p, u_dt), value));\n"
	"}\n";

/* Gas comes in, burns, shines and swells.  s: kelvin over the air, fuel, air left, soot. */
static const gchar *react_source =
	HEAD S_MAP K_MAP G_MAP BURNERS BY_WEIGHT WARM OUT16 OUT16B
	"uniform float u_rich;\n"        /* fuel of the gas of a burner */
	"uniform float u_hottest;\n"     /* K that burning all air would give */
	"uniform float u_shines;\n"      /* of the heat, at once */
	"uniform float u_soot;\n"        /* kg for each kg of air burnt, for good */
	"uniform float u_glow;\n"
	"uniform int u_lit;\n"
	"uniform float u_mixes;\n"
	"void main () {\n" CELL
	"	vec4 v = max (texelFetch (u_s, c, 0), vec4 (0.11, 0.0, 0.0, 0.0));\n"
	"	float solid = texelFetch (u_solid, c, 0).x;\n"
	"	if (solid > 0.5) { imageStore (o_a, c, vec4 (1.0, 0.0, 1.0, 0.0)); imageStore (o_b, c, vec4 (0.0, 0.0, 0.0, 1.0)); return; }\n"
	"	if (ring (c)) { imageStore (o_a, c, vec4 (1.0, 0.0, 1.0, 0.0)); imageStore (o_b, c, vec4 (0.0)); return; }\n"
	"	float turns = texelFetch (u_g, c, 0).w;\n"
	/* eddies that are finer than the cells carry gas to and fro (Smagorinsky) */
	"	float mixes = min (u_mixes * turns * u_dt, 0.14), hot = open_ (v).x;\n"
	"	vec4 sum = vec4 (0.0);\n"
	"	for (int j = 0; j < 6; j++) {\n"
	"		ivec3 a = c + (j < 3 ? AX[j] : -AX[j - 3]);\n"
	"		vec4 f = texelFetch (u_s, a, 0);\n"
	"		hot = max (hot, 293.15 / max (f.x, 0.11) - 293.15);\n"
	"		if (a.y > 0 && texelFetch (u_solid, a, 0).x < 0.5) sum += f - v;\n"
	"	}\n"
	"	vec4 s = open_ (max (v + mixes * sum, vec4 (0.11, 0.0, 0.0, 0.0)));\n"
	"	s.z = min (s.z, 1.0);\n"
	"	float t0 = 293.15 + s.x, swells = 0.0;\n"
	"	for (int i = 0; i < u_burners; i++) {\n"
	"		vec3 d = vec3 (c) + 0.5 - burners[i].at.xyz;\n"
	"		float r = dot (d, d) / (burners[i].at.w * burners[i].at.w);\n"
	"		if (r >= 1.0) continue;\n"
	"		float in_ = burners[i].give.x * (1.0 - r) * (293.15 + s.x) / 293.15;\n"       /* 1/s, by the weight of the gas that is there */
	"		float share = 1.0 - exp (-in_ * u_dt);\n"
	"		s.x = mix (s.x, burners[i].give.z, share);\n"
	"		s.y = mix (s.y, u_rich, share);\n"
	"		s.z = mix (s.z, 0.0, share);\n"
	"		if (burners[i].give.w > 0.0) s.w = mix (s.w, burners[i].give.w, share);\n"
	"		s.x += burners[i].give.y * (1.0 - r);\n"
	"		swells += in_;\n"
	"	}\n"
	/* eddies mix them: the faster it turns, the faster it burns */
	/* and in a larger cell the two take longer to find each other: by the time in which something
	 * light rises through it (McDermott et al., the mixing time of FDS); set for cells of 25 mm */
	"	float quick = clamp (4.0 + 0.4 * turns, 4.0, 20.0) * clamp (sqrt (0.025 / u_h), 0.2, 1.5);\n"
	"	float dense = 293.15 / (293.15 + s.x);\n"
	"	float burns = min (s.y, s.z) * (1.0 - exp (-quick * u_dt));\n"
	/* cold gas does not burn unless something hot is beside it */
	"	if (u_lit == 0 || (hot < 250.0 && (u_burners == 0 || u_lit == 2))) burns = 0.0;\n"
	"	s.y -= burns; s.z -= burns;\n"
	"	s.x += burns * u_hottest * (1.0 - u_shines);\n"
	/* soot comes where there is more fuel than air, glows, and burns off where there is air */
	"	float rich = clamp (s.y / max (s.y + s.z, 1e-4), 0.0, 1.0);\n"
	/* no more of it than such flames have: some g for a kg of gas */
	"	s.w += burns * u_soot + max (min (burns * 0.008 * u_glow * (0.25 + rich), 0.009 * u_glow - s.w), 0.0);\n"
	"	float stays = min (s.w, u_soot * (1.0 - s.z));\n"
	"	s.w = mix (stays, s.w, exp (-u_dt * 14.0 * s.z * clamp ((s.x - 500.0) / 500.0, 0.0, 1.0)));\n"
	/* it shines its heat away, by the fourth power and by what glows in it */
	"	float kelvin = 293.15 + s.x;\n"
	"	float lost = (0.10 + 120.0 * min (s.w, 0.015)) * 330.0 * pow (kelvin / 1300.0, 4.0) * u_dt;\n"
	"	if (s.x > 0.0) s.x = max (s.x - min (lost, 0.3 * s.x), 0.0);\n"
	"	s.x = min (s.x, 2100.0);\n"
	"	swells += log ((293.15 + s.x) / max (t0, 200.0)) / u_dt;\n"
	"	imageStore (o_a, c, close_ (s));\n"
	"	imageStore (o_b, c, vec4 (clamp (swells, -20.0, 60.0), burns * u_hottest / u_dt * dense, turns, 0.0));\n"
	"}\n";

/* curl of the flow at the middle of each cell, and its size */
static const gchar *curl_source =
	HEAD V_MAP OUT16
	"vec3 v (ivec3 c) { return texelFetch (u_v, clamp (c, ivec3 (0), u_n - 1), 0).xyz; }\n"
	"void main () {\n" CELL
	"	vec3 w;\n"
	"	for (int k = 0; k < 3; k++) {\n"
	"		int a = (k + 1) % 3, b = (k + 2) % 3;\n"
	"		w[k] = 0.25 / u_h * ((v (c + AX[a])[b] + v (c + AX[a] + AX[b])[b] - v (c - AX[a])[b] - v (c - AX[a] + AX[b])[b])\n"
	"		                     - (v (c + AX[b])[a] + v (c + AX[b] + AX[a])[a] - v (c - AX[b])[a] - v (c - AX[b] + AX[a])[a]));\n"
	"	}\n"
	"	imageStore (o_a, c, ring (c) ? vec4 (0.0) : vec4 (w, length (w)));\n"
	"}\n";

/* m/s, of each of the finer and finer eddies in the air round a fire: on a calm day, and for each
 * m/s of wind.  The first is set so that a pool fire of 60 kW has the plume of McCaffrey; the
 * second is about how gusty wind is over open ground. */
#define STIRS_CALM (0.18f)
#define STIRS_WIND (0.10f)

static const gchar *push_source =
	HEAD V_MAP W_MAP S_MAP K_MAP BURNERS OUT16
	"uniform float u_swirl;\n"
	"uniform float u_mixes;\n"
	"uniform vec3 u_gust;\n"         /* what the wind changed by */
	"uniform vec3 u_wind;\n"
	"uniform float u_over;\n"        /* m of cell 0 over the ground */
	"uniform int u_bursts;\n"        /* the last ones of the burners push outwards */
	"float profile (int y) { return pow (clamp ((float (y) + 0.5) * u_h / 2.0, 0.02, 4.0), 0.16); }\n"
	"uniform float u_time;\n"
	"uniform float u_stirs;\n"
	"uniform float u_heavy;\n"      /* of drops in the unburnt gas, for each part of it */
	/* The air that comes in is never still.  Without its small eddies a flame stands as one
	 * smooth column, twice as high as real ones and three times as hot on its axis. */
	"vec3 stirs (vec3 p) {\n"
	"	vec3 s = vec3 (0.0);\n"
	"	float a = u_stirs, f = 5.0;\n"
	"	for (int i = 0; i < 3; i++) {\n"
	"		vec3 q = p * f + float (i) * vec3 (1.7, 4.1, 2.9);\n"
	"		float t = u_time * (1.1 + 0.9 * float (i));\n"
	"		s += a * vec3 (sin (q.y + 1.3 * t) + cos (q.z - t), sin (q.z + 0.8 * t) + cos (q.x + 1.2 * t), sin (q.x - 1.1 * t) + cos (q.y + 0.9 * t));\n"
	"		a *= 0.7; f *= 1.9;\n"
	"	}\n"
	"	return s;\n"
	"}\n"
	"vec3 swirl (ivec3 c) {\n"
	"	vec4 w = texelFetch (u_w, c, 0);\n"
	"	vec3 n = vec3 (texelFetch (u_w, c + AX[0], 0).w - texelFetch (u_w, c - AX[0], 0).w, texelFetch (u_w, c + AX[1], 0).w - texelFetch (u_w, c - AX[1], 0).w,\n"
	"	               texelFetch (u_w, c + AX[2], 0).w - texelFetch (u_w, c - AX[2], 0).w);\n"
	"	return u_swirl * u_h * cross (n, w.xyz) / sqrt (dot (n, n) + 1e-4);\n"
	"}\n"
	"bool shut (ivec3 c) { return c.y <= 0 || texelFetch (u_solid, c, 0).x > 0.5; }\n"
	"void main () {\n" CELL
	"	vec3 v = texelFetch (u_v, c, 0).xyz;\n"
	"	vec3 blows = (u_wind + stirs (vec3 (c) * u_h)) * profile (c.y);\n"
	"	if (any (equal (c, ivec3 (0)))) { imageStore (o_a, c, vec4 (blows * vec3 (c.y > 0), 0.0)); return; }\n"
	"	vec3 here = ring (c) ? vec3 (0.0) : swirl (c);\n"
	"	for (int k = 0; k < 3; k++) {\n"
	"		ivec3 b = c - AX[k];\n"
	"		if (shut (c) || shut (b)) { v[k] = 0.0; continue; }\n"
	"		if (ring (c) && ring (b)) { v[k] = blows[k]; continue; }\n"
	"		v[k] += u_gust[k] * profile (c.y);\n"
	/* What comes in on the far sides has the speed of the air out there.  Looked up along the
	 * flow it would only find itself, and a draught in the lee would feed itself without end.
	 * (On the near sides cell 0 holds the wind.) */
	"		if (ring (c) && v[k] < 0.0) v[k] = mix (v[k], blows[k], min (-v[k] * u_dt / u_h, 1.0));\n"
	"		if (!ring (c)) {\n"
	"			float to = min (u_mixes * texelFetch (u_w, c, 0).w * u_dt, 0.14), here_ = texelFetch (u_v, c, 0)[k], sum = 0.0;\n"
	"			for (int j = 0; j < 6; j++) {\n"
	"				ivec3 a = c + (j < 3 ? AX[j] : -AX[j - 3]);\n"
	"				if (!shut (a)) sum += texelFetch (u_v, a, 0)[k] - here_;\n"
	"			}\n"
	"			v[k] += to * sum;\n"
	"		}\n"
	"		v[k] += u_dt * 0.5 * (here[k] + (ring (b) ? here[k] : swirl (b)[k]));\n"
	/* what it is lighter than the air round it, by its own weight */
	"		if (k == 1) {\n"
	"			vec4 hot = 0.5 * (texelFetch (u_s, c, 0) + texelFetch (u_s, b, 0));\n"
	"			v.y += u_dt * 9.81 * (1.0 / (clamp (hot.x, 0.11, 1.3) + u_heavy * min (hot.y, 4.0)) - 1.0);\n"
	"		}\n"
	"		vec3 p = vec3 (c) + 0.5 - 0.5 * vec3 (AX[k]);\n"
	"		for (int i = 0; i < u_burners; i++) {\n"
	"			vec3 d = p - burners[i].at.xyz;\n"
	"			float r = length (d) / burners[i].at.w;\n"
	"			if (i >= u_burners - u_bursts) {\n"
	"				if (r < 2.5) v[k] += burners[i].v.x * d[k] / burners[i].at.w * (r < 1.0 ? 1.0 : 1.0 / (r * r * r));\n"
	"			}\n"
	"			else if (burners[i].v.w > 0.0 && r < 1.0) v[k] = burners[i].give.x > 0.0 ? mix (v[k], burners[i].v[k], 0.9) : v[k] + burners[i].v[k] * (1.0 - r);\n"
	"		}\n"
	"	}\n"
	"	imageStore (o_a, c, vec4 (v, 0.0));\n"
	"}\n";

#define B_IO   "layout(std430, binding = 1) buffer BB { float B[]; };\n"
#define P_IO   "layout(std430, binding = 0) buffer BP { float P[]; };\n"
#define M_IN   "layout(std430, binding = 2) readonly buffer BM { vec4 M[]; };\n"

static const gchar *outflow_source =
	HEAD AT V_MAP G_MAP M_IN B_IO
	"void main () {\n" CELL
	"	int i = at (c);\n"
	"	vec4 m = M[i];\n"
	"	if (ring (c) || m.x + m.y + m.z + m.w + M[i - 1].x + M[i - u_n.x].y + M[i - u_n.x * u_n.y].z <= 0.0) { B[i] = 0.0; return; }\n"
	"	vec3 v = texelFetch (u_v, c, 0).xyz;\n"
	"	float out_ = texelFetch (u_v, c + AX[0], 0).x + texelFetch (u_v, c + AX[1], 0).y + texelFetch (u_v, c + AX[2], 0).z - v.x - v.y - v.z;\n"
	"	B[i] = u_h * texelFetch (u_g, c, 0).x - out_;\n"
	"}\n";

/* Of a level: u_n is its size, u_from where it begins. */
#define AROUND \
	"uniform int u_from;\n" \
	"float around (ivec3 c, int i, out float d) {\n" \
	"	vec4 m = M[i];\n" \
	"	int y = u_n.x, z = u_n.x * u_n.y;\n" \
	"	float s = 0.0;\n" \
	"	d = m.w + m.x + m.y + m.z;\n" \
	"	if (m.x > 0.0) s += m.x * P[i + 1];\n" \
	"	if (m.y > 0.0) s += m.y * P[i + y];\n" \
	"	if (m.z > 0.0) s += m.z * P[i + z];\n" \
	"	if (c.x > 0) { float g = M[i - 1].x; d += g; s += g * P[i - 1]; }\n" \
	"	if (c.y > 0) { float g = M[i - y].y; d += g; s += g * P[i - y]; }\n" \
	"	if (c.z > 0) { float g = M[i - z].z; d += g; s += g * P[i - z]; }\n" \
	"	return s;\n" \
	"}\n"

static const gchar *smooth_source =
	HEAD AT P_IO B_IO M_IN AROUND
	"uniform int u_color;\n"
	"void main () {\n"
	"	ivec3 c = ivec3 (gl_GlobalInvocationID);\n"
	"	c.x = 2 * c.x + ((c.y + c.z + u_color) & 1);\n"
	"	if (any (greaterThanEqual (c, u_n))) return;\n"
	"	int i = u_from + at (c);\n"
	"	float d;\n"
	"	float s = around (c, i, d);\n"
	"	if (d > 1e-6) P[i] = (s + B[i]) / d;\n"
	"}\n";

static const gchar *restrict_source =
	HEAD AT P_IO B_IO M_IN AROUND
	"uniform ivec3 u_next;\n"
	"uniform int u_to;\n"
	"void main () {\n"
	"	ivec3 q = ivec3 (gl_GlobalInvocationID);\n"
	"	if (any (greaterThanEqual (q, u_next))) return;\n"
	"	float sum = 0.0;\n"
	"	for (int k = 0; k < 8; k++) {\n"
	"		ivec3 c = 2 * q + ivec3 (k & 1, (k >> 1) & 1, k >> 2);\n"
	"		if (any (greaterThanEqual (c, u_n))) continue;\n"
	"		int i = u_from + at (c);\n"
	"		float d;\n"
	"		float s = around (c, i, d);\n"
	"		if (d > 1e-6) sum += B[i] + s - d * P[i];\n"
	"	}\n"
	"	int to = u_to + q.x + u_next.x * (q.y + u_next.y * q.z);\n"
	"	B[to] = sum;\n"
	"	P[to] = 0.0;\n"
	"}\n";

static const gchar *prolong_source =
	HEAD AT P_IO M_IN AROUND
	"uniform ivec3 u_next;\n"
	"uniform int u_to;\n"
	"void main () {\n" CELL
	"	int i = u_from + at (c);\n"
	"	ivec3 q = c / 2;\n"
	"	float d;\n"
	"	d = M[i].w + M[i].x + M[i].y + M[i].z;\n"
	"	if (c.x > 0) d += M[i - 1].x;\n"
	"	if (c.y > 0) d += M[i - u_n.x].y;\n"
	"	if (c.z > 0) d += M[i - u_n.x * u_n.y].z;\n"
	"	if (d > 1e-6) P[i] += P[u_to + q.x + u_next.x * (q.y + u_next.y * q.z)];\n"
	"}\n";

static const gchar *correct_source =
	HEAD AT V_MAP P_IO K_MAP S_MAP LIGHT OUT16
	"bool shut (ivec3 c) { return c.y <= 0 || texelFetch (u_solid, c, 0).x > 0.5; }\n"
	"void main () {\n" CELL
	"	vec3 v = texelFetch (u_v, c, 0).xyz;\n"
	"	int i = at (c), s[3] = int[3] (1, u_n.x, u_n.x * u_n.y);\n"
	"	for (int k = 0; k < 3; k++) {\n"
	"		ivec3 b = c - AX[k];\n"
	"		if (c[k] == 0 || shut (c) || shut (b) || (ring (c) && ring (b))) continue;\n"
	/* the pressure outside is 0 */
	"		v[k] += light_ (b, c) * ((ring (b) ? 0.0 : P[i - s[k]]) - (ring (c) ? 0.0 : P[i]));\n"
	"	}\n"
	"	imageStore (o_a, c, vec4 (clamp (v, vec3 (-120.0), vec3 (120.0)), 0.0));\n"
	"}\n";

/* What happens in each layer from the floor up, in whole numbers, for cards add no others:
 * heat set free, light, where that is along x and z, cells with flames in them. */
static const gchar *layers_source =
	HEAD V_MAP S_MAP G_MAP BY_WEIGHT
	"layout(std430, binding = 1) buffer BY { uint L[]; };\n"
	"void main () {\n" CELL
	"	if (ring (c)) return;\n"
	"	vec4 s = open_ (texelFetch (u_s, c, 0));\n"
	"	float heat = texelFetch (u_g, c, 0).y;\n"
	"	float light = clamp ((s.x - 500.0) / 900.0, 0.0, 1.5);\n"
	"	light *= light * light * min (s.w * 100.0, 1.0);\n"
	"	int l = 10 * c.y;\n"
	"	atomicAdd (L[l], uint (clamp (heat, 0.0, 60000.0) * 8.0));\n"
	/* a small flame in a wind has nothing bright: then it is where it burns */
	"	uint e = uint (light * 64.0 + min (heat / 200.0, 1.5));\n"
	"	if (e > 0u) { atomicAdd (L[l + 1], e); atomicAdd (L[l + 2], e * uint (c.x)); atomicAdd (L[l + 3], e * uint (c.z)); }\n"
	"	if (s.x > 550.0 && (heat > 200.0 || s.w > 0.002)) atomicAdd (L[l + 4], 1u);\n"
	/* what leaves: through the cells beside the ring */
	"	vec3 v = texelFetch (u_v, c, 0).xyz, w = vec3 (texelFetch (u_v, c + AX[0], 0).x, texelFetch (u_v, c + AX[1], 0).y, texelFetch (u_v, c + AX[2], 0).z);\n"
	"	float gone = 0.0;\n"
	"	for (int k = 0; k < 3; k++) {\n"
	"		if (c[k] == u_n[k] - 2) gone += max (w[k], 0.0);\n"
	"		if (k != 1 && c[k] == 1) gone += max (-v[k], 0.0);\n"
	"	}\n"
	"	float dense = 293.15 / (293.15 + max (s.x, 0.0));\n"
	"	uint takes = uint (gone * s.w * dense * 1.0e5);\n"
	"	if (takes > 0u) { atomicAdd (L[l + 7], takes / 8u * uint (c.x)); atomicAdd (L[l + 8], takes / 8u * uint (c.z)); atomicAdd (L[l + 9], takes / 8u); }\n"
	"	if (gone > 0.0) { atomicAdd (L[l + 5], takes); atomicAdd (L[l + 6], uint (gone * max (s.x, 0.0) * dense)); }\n"
	"}\n";

static const gchar *read_source =
	HEAD AT V_MAP S_MAP BY_WEIGHT
	"layout(std430, binding = 1) writeonly buffer BO { float O[]; };\n"
	"void main () {\n" CELL
	"	int i = 7 * at (c);\n"
	"	vec4 s = open_ (texelFetch (u_s, c, 0));\n"
	"	vec3 v = texelFetch (u_v, c, 0).xyz;\n"
	"	for (int k = 0; k < 3; k++)\n"
	"		O[i + k] = 0.5 * (v[k] + texelFetch (u_v, min (c + AX[k], u_n - 1), 0)[k]);\n"
	"	for (int k = 0; k < 4; k++) O[i + 3 + k] = s[k];\n"
	"}\n";

/* The box goes on: what was at c + u_by is at c now.  What comes in at its sides is u_fill, for the
 * flow (u_flow) thinner towards the ground as the wind is. */
static const gchar *shift_source =
	HEAD S_MAP OUT16
	"uniform ivec3 u_by;\n"
	"uniform vec4 u_fill;\n"
	"uniform int u_flow;\n"
	"void main () {\n" CELL
	"	ivec3 from = c + u_by;\n"
	"	bool in_ = all (greaterThan (from, ivec3 (0))) && all (lessThan (from, u_n - 1));\n"
	"	vec4 new_ = u_fill;\n"
	"	if (u_flow == 1) new_ *= c.y > 0 ? pow (clamp ((float (c.y) + 0.5) * u_h / 2.0, 0.02, 4.0), 0.16) : 0.0;\n"
	"	imageStore (o_a, c, in_ ? texelFetch (u_s, from, 0) : new_);\n"
	"}\n";

/* A blast throws the smoke outwards: each shell goes to where as much air lies within it as before
 * and the hole besides, so none is lost; but for what is torn apart on the way (u_keeps).  The hole
 * is no ball but ragged, as they are. */
static const gchar *clear_source =
	HEAD S_MAP K_MAP OUT16
	"uniform vec4 u_hole;\n"         /* cells: its middle, and how wide it is now */
	"uniform float u_was;\n"         /* and was */
	"uniform float u_keeps;\n"       /* of what is close round it, in this step */
	"void main () {\n" CELL
	"	vec4 now = texelFetch (u_s, c, 0);\n"
	"	vec3 d = vec3 (c) + 0.5 - u_hole.xyz;\n"
	"	float r = max (length (d), 1e-3);\n"
	"	vec3 n = d / r * 2.3;\n"
	"	float rough = 1.0 + 0.16 * sin (n.x * 1.9 + 1.0) * sin (n.y * 2.3 + 2.0) + 0.13 * sin (n.z * 3.7 + n.x * 2.1) + 0.07 * sin (n.y * 7.1 + n.z * 5.3) * sin (n.x * 6.1);\n"
	"	float old = u_was * rough, wide = u_hole.w * rough;\n"
	"	float cube = r * r * r - wide * wide * wide + old * old * old;\n"
	"	vec4 from = vec4 (0.0, 0.0, 1.0, 0.0);\n"
	"	if (cube > 0.0 && texelFetch (u_solid, c, 0).x < 0.5) from = texture (u_s, (u_hole.xyz + d / r * pow (cube, 1.0 / 3.0)) / vec3 (u_n));\n"
	"	from.yw *= mix (u_keeps, 1.0, smoothstep (1.1, 1.5, r / max (wide, 1e-3)));\n"
	/* the heat stays: that is what lrg_flame_push() is for */
	"	imageStore (o_a, c, ring (c) ? now : vec4 (now.x, from.yzw));\n"
	"}\n";

/* ==========================================================================
 * The box
 * ========================================================================== */

static void
run_on (LrgFlame   *self,
        guint       which,
        const gint *n)
{
	const guint x = (guint) (which == P_SMOOTH ? (n[0] + 1) / 2 : n[0]);

	lrg_gpu_program_set_ints (self->program[which], "u_n", n, 3);
	lrg_gpu_compute_dispatch (self->compute, self->program[which], (x + 3u) / 4u, ((guint) n[1] + 3u) / 4u, ((guint) n[2] + 3u) / 4u);
	lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_STORAGE | LRG_GPU_BARRIER_TEXTURE | LRG_GPU_BARRIER_IMAGE);
}

static void
run (LrgFlame *self,
     guint     which)
{
	run_on (self, which, self->n);
}

static void
swap (LrgGpuTexture3D **a,
      LrgGpuTexture3D **b)
{
	LrgGpuTexture3D *t = *a;

	*a = *b;
	*b = t;
}

static GQuark
programs_quark (void)
{
	static GQuark quark = 0;

	if (quark == 0)
		quark = g_quark_from_static_string ("lrg-flame-programs");
	return quark;
}

/* The programs of a card: compiled once, and there as long as somebody holds them.  A box more
 * would else stop the game for 20 to 300 ms. */
FlamePrograms *
_lrg_flame_programs_ref (LrgGpuCompute  *compute,
                         GError        **error)
{
	const gchar   *source[N_PROGRAMS];
	FlamePrograms *self = g_object_get_qdata (G_OBJECT (compute), programs_quark ());
	guint          i;

	if (self != NULL)
	{
		self->refs++;
		return self;
	}
	source[P_FACES] = faces_source;
	source[P_COARSER] = coarser_source;
	source[P_CARRY_V] = carry_v_source;
	source[P_BACK_V] = back_v_source;
	source[P_CARRY_S] = carry_s_source;
	source[P_BACK_S] = back_s_source;
	source[P_REACT] = react_source;
	source[P_CURL] = curl_source;
	source[P_PUSH] = push_source;
	source[P_OUTFLOW] = outflow_source;
	source[P_SMOOTH] = smooth_source;
	source[P_RESTRICT] = restrict_source;
	source[P_PROLONG] = prolong_source;
	source[P_CORRECT] = correct_source;
	source[P_LAYERS] = layers_source;
	source[P_READ] = read_source;
	source[P_SHIFT] = shift_source;
	source[P_CLEAR] = clear_source;
	self = g_new0 (FlamePrograms, 1);
	self->refs = 1;
	self->compute = g_object_ref (compute);
	g_object_set_qdata (G_OBJECT (compute), programs_quark (), self);
	for (i = 0; i < N_PROGRAMS; i++)
	{
		self->program[i] = lrg_gpu_program_new (compute, "flame", source[i], NULL, error);
		if (self->program[i] == NULL)
		{
			_lrg_flame_programs_unref (self);
			return NULL;
		}
	}
	return self;
}

void
_lrg_flame_programs_unref (FlamePrograms *self)
{
	guint i;

	if (self == NULL || --self->refs > 0)
		return;
	g_object_set_qdata (G_OBJECT (self->compute), programs_quark (), NULL);
	for (i = 0; i < N_PROGRAMS; i++)
		g_clear_object (&self->program[i]);
	g_object_unref (self->compute);
	g_free (self);
}

LrgFlame *
lrg_flame_new (const gfloat   *corner,
               const gfloat   *size,
               gfloat          cell,
               LrgGpuCompute  *compute,
               GError        **error)
{
	g_autoptr(LrgFlame) self = NULL;
	gint                n[3];
	guint               i, k;
	gboolean            good = TRUE;

	g_return_val_if_fail (corner != NULL && size != NULL, NULL);
	g_return_val_if_fail (LRG_IS_GPU_COMPUTE (compute), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	self = g_object_new (LRG_TYPE_FLAME, NULL);
	self->compute = g_object_ref (compute);
	self->h = isfinite (cell) ? CLAMP (cell, 0.01f, 1.0f) : 0.05f;
	for (k = 0; k < 3; k++)
	{
		self->corner[k] = isfinite (corner[k]) ? corner[k] : 0.0f;
		self->n[k] = CLAMP (((gint) ceilf ((isfinite (size[k]) ? size[k] : 1.0f) / self->h - 1e-3f) + 7) / 8 * 8, 16, MOST_CELLS);
		n[k] = self->n[k];
	}
	self->total = (gsize) n[0] * (gsize) n[1] * (gsize) n[2];
	for (i = 0; i < FLAME_LEVELS; i++)
	{
		memcpy (self->size[i], n, sizeof n);
		self->offset[i] = (gint) self->all;
		self->all += (gsize) n[0] * (gsize) n[1] * (gsize) n[2];
		self->n_levels++;
		if (MAX (MAX (n[0], n[1]), n[2]) <= 6)
			break;
		for (k = 0; k < 3; k++)
			n[k] = (n[k] + 1) / 2;
	}
	self->programs = _lrg_flame_programs_ref (compute, error);
	good = self->programs != NULL;
	for (i = 0; i < N_PROGRAMS && good; i++)
		self->program[i] = self->programs->program[i];
#define FIELD(name) \
	if (good) { self->name = lrg_gpu_texture3d_new (compute, LRG_GPU_TEXEL_RGBA16F, (guint) self->n[0], (guint) self->n[1], (guint) self->n[2], error); good = self->name != NULL; }
#define BUFFER(name, bytes) \
	if (good) { self->name = lrg_gpu_buffer_new (compute, (bytes), NULL, error); good = self->name != NULL; }
	FIELD (v)
	FIELD (w)
	FIELD (x)
	FIELD (s)
	FIELD (r)
	FIELD (q)
	FIELD (g)
	if (good)
	{
		self->solid = lrg_gpu_texture3d_new (compute, LRG_GPU_TEXEL_R32F, (guint) self->n[0], (guint) self->n[1], (guint) self->n[2], error);
		good = self->solid != NULL;
	}
	BUFFER (p, 4u * self->all)
	BUFFER (b, 4u * self->all)
	BUFFER (m, 16u * self->all)
	BUFFER (givers, 48u * FLAME_BURNERS)
	BUFFER (layers, 40u * (gsize) self->n[1])
	BUFFER (out, 28u * self->total)
#undef FIELD
#undef BUFFER
	if (!good)
		return NULL;
	lrg_gpu_buffer_clear (self->p);
	lrg_gpu_buffer_clear (self->b);
	lrg_gpu_buffer_clear (self->m);
	self->shut = g_new0 (guint8, self->total);
	self->fresh = self->solids_new = TRUE;
	return g_steal_pointer (&self);
}

void
lrg_flame_get_box (LrgFlame *self,
                   gfloat   *out_min,
                   gfloat   *out_max,
                   gfloat   *out_cell)
{
	guint k;

	g_return_if_fail (LRG_IS_FLAME (self));
	g_return_if_fail (out_min != NULL && out_max != NULL);
	for (k = 0; k < 3; k++)
	{
		out_min[k] = self->corner[k];
		out_max[k] = self->corner[k] + self->h * (gfloat) self->n[k];
	}
	if (out_cell != NULL)
		*out_cell = self->h;
}

void
lrg_flame_set_fuel (LrgFlame           *self,
                    const LrgFlameFuel *fuel)
{
	g_return_if_fail (LRG_IS_FLAME (self));
	g_return_if_fail (fuel != NULL);
	/* no heat at all is smoke without fire */
	if (!(fuel->heat > 1e5 || fuel->heat == 0.0) || !(fuel->smoke >= 0.0 && fuel->smoke < 1.0) || !(fuel->glow >= 0.0))
		return;
	self->fuel = *fuel;
}

gboolean
lrg_flame_set_burner (LrgFlame     *self,
                      guint         id,
                      const gfloat *point,
                      gfloat        radius,
                      const gfloat *velocity,
                      gdouble       rate)
{
	FlameBurner one;
	guint       i, k;

	g_return_val_if_fail (LRG_IS_FLAME (self), FALSE);
	g_return_val_if_fail (point != NULL, FALSE);
	for (i = 0; i < self->burners->len; i++)
		if (g_array_index (self->burners, FlameBurner, i).id == id)
			break;
	if (!(rate > 0.0) || !isfinite (rate) || !(radius > 0.0f) || !isfinite (point[0] + point[1] + point[2]))
	{
		if (i < self->burners->len)
			g_array_remove_index_fast (self->burners, i);
		return TRUE;
	}
	if (i == self->burners->len && self->burners->len >= FLAME_BURNERS)
		return FALSE;
	memset (&one, 0, sizeof one);
	one.id = id;
	one.radius = radius;
	one.rate = rate;
	one.blows = velocity != NULL;
	for (k = 0; k < 3; k++)
	{
		one.point[k] = point[k];
		one.velocity[k] = velocity != NULL && isfinite (velocity[k]) ? velocity[k] : 0.0f;
	}
	if (i < self->burners->len)
	{
		FlameBurner *old = &g_array_index (self->burners, FlameBurner, i);

		/* what it gives into is counted once */
		if (memcmp (old->point, one.point, sizeof one.point) == 0 && old->radius == one.radius)
		{
			one.wide = old->wide;
			one.volume = old->volume;
		}
		*old = one;
	}
	else
		g_array_append_val (self->burners, one);
	return TRUE;
}

gboolean
lrg_flame_set_solid (LrgFlame     *self,
                     guint         id,
                     const gfloat *matrix,
                     const gfloat *half,
                     guint         round)
{
	FlameSolid one;
	guint      i, k, j;

	g_return_val_if_fail (LRG_IS_FLAME (self), FALSE);
	for (i = 0; i < self->solids->len; i++)
		if (g_array_index (self->solids, FlameSolid, i).id == id)
			break;
	if (matrix == NULL || half == NULL)
	{
		if (i < self->solids->len)
		{
			g_array_remove_index_fast (self->solids, i);
			self->solids_new = TRUE;
		}
		return TRUE;
	}
	if (i == self->solids->len && self->solids->len >= FLAME_SOLIDS)
		return FALSE;
	memset (&one, 0, sizeof one);
	one.id = id;
	one.round = round;
	for (k = 0; k < 3; k++)
	{
		/* its axes, by themselves and by its half size: 1 at its faces */
		const gfloat *axis = matrix + 4 * k;
		const gfloat  square = axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2];
		const gfloat  by = 1.0f / MAX (square * MAX (half[k], 1e-4f), 1e-9f);

		for (j = 0; j < 3; j++)
			one.rows[4 * k + j] = axis[j] * by;
		one.rows[4 * k + 3] = -(axis[0] * matrix[12] + axis[1] * matrix[13] + axis[2] * matrix[14]) * by;
	}
	for (k = 0; k < 3; k++)
	{
		const gfloat reach = fabsf (matrix[k]) * half[0] + fabsf (matrix[4 + k]) * half[1] + fabsf (matrix[8 + k]) * half[2];

		one.low[k] = matrix[12 + k] - reach;
		one.high[k] = matrix[12 + k] + reach;
	}
	if (i < self->solids->len)
	{
		FlameSolid *old = &g_array_index (self->solids, FlameSolid, i);

		if (memcmp (old, &one, sizeof one) == 0)
			return TRUE;
		*old = one;
	}
	else
		g_array_append_val (self->solids, one);
	self->solids_new = TRUE;
	return TRUE;
}

void
lrg_flame_set_wind (LrgFlame     *self,
                    const gfloat *velocity)
{
	guint k;

	g_return_if_fail (LRG_IS_FLAME (self));
	g_return_if_fail (velocity != NULL);
	for (k = 0; k < 3; k++)
		self->wind[k] = isfinite (velocity[k]) ? CLAMP (velocity[k], -60.0f, 60.0f) : 0.0f;
}

void
lrg_flame_clear (LrgFlame     *self,
                 const gfloat *point,
                 gfloat        radius,
                 gfloat        seconds,
                 gfloat        keeps)
{
	FlameHole one;

	g_return_if_fail (LRG_IS_FLAME (self));
	g_return_if_fail (point != NULL);
	if (!(radius > 0.0f) || !isfinite (radius + point[0] + point[1] + point[2]) || !(seconds >= 0.0f) || !isfinite (seconds) || !(keeps >= 0.0f) || self->holes->len >= 16u)
		return;
	memcpy (one.point, point, sizeof one.point);
	one.radius = radius;
	one.keeps = CLAMP (keeps, 1e-3f, 1.0f);
	one.lasts = MAX (seconds, 1e-3f);
	one.age = 0.0f;
	g_array_append_val (self->holes, one);
}

void
lrg_flame_push (LrgFlame     *self,
                const gfloat *point,
                gfloat        radius,
                gfloat        speed,
                gdouble       joules)
{
	FlamePush one;

	g_return_if_fail (LRG_IS_FLAME (self));
	g_return_if_fail (point != NULL);
	if (!(radius > 0.0f) || !isfinite (speed) || !isfinite (joules) || self->pushes->len >= 16u)
		return;
	memcpy (one.point, point, sizeof one.point);
	one.radius = radius;
	one.speed = CLAMP (speed, -100.0f, 100.0f);
	one.joules = MAX (joules, 0.0);
	g_array_append_val (self->pushes, one);
}

void
lrg_flame_wake (LrgFlame     *self,
                const gfloat *from,
                const gfloat *to,
                gfloat        radius)
{
	gfloat low[3], high[3];

	g_return_if_fail (LRG_IS_FLAME (self));
	g_return_if_fail (from != NULL && to != NULL);
	lrg_flame_get_box (self, low, high, NULL);
	_lrg_smoke_threads_add (self->threads, low, high, from, to, radius);
}

void
lrg_flame_set_lit (LrgFlame *self,
                   gboolean  lit)
{
	guint i;

	g_return_if_fail (LRG_IS_FLAME (self));
	if (lit == !self->unlit)
		return;
	self->unlit = !lit;
	self->spreads = 0.0f;
	if (!lit || self->fresh)
		return;
	/* from the burners on, by what is hot */
	self->spreads = 2.0f;
	for (i = 0; i < self->burners->len; i++)
	{
		const FlameBurner *one = &g_array_index (self->burners, FlameBurner, i);
		const gfloat       wide = MAX (one->radius, 1.5f * self->h);

		lrg_flame_push (self, one->point, wide, 1.0f, 1.2 * 1150.0 * 4.0 * (gdouble) (wide * wide * wide) * 900.0);
	}
}

void
lrg_flame_set_offline (LrgFlame *self,
                       gboolean  offline)
{
	g_return_if_fail (LRG_IS_FLAME (self));
	self->offline = offline;
}

void
lrg_flame_set_look (LrgFlame *self,
                    gfloat    brightness,
                    gfloat    detail,
                    guint     steps)
{
	g_return_if_fail (LRG_IS_FLAME (self));
	self->brightness = CLAMP (brightness, 0.0f, 100.0f);
	self->detail = CLAMP (detail, 0.0f, 1.0f);
	self->steps = CLAMP (steps, 16u, 256u);
}

/* ==========================================================================
 * A step
 * ========================================================================== */

/* Whether the middle of cell @c is in @one. */
static gboolean
is_in (LrgFlame         *self,
       const FlameSolid *one,
       const gint       *c)
{
	const gfloat p[3] = { self->corner[0] + ((gfloat) c[0] + 0.5f) * self->h, self->corner[1] + ((gfloat) c[1] + 0.5f) * self->h, self->corner[2] + ((gfloat) c[2] + 0.5f) * self->h };
	gfloat       q[3];
	guint        k;

	for (k = 0; k < 3; k++)
		q[k] = one->rows[4 * k] * p[0] + one->rows[4 * k + 1] * p[1] + one->rows[4 * k + 2] * p[2] + one->rows[4 * k + 3];
	if (one->round == 0u)
		return fabsf (q[0]) <= 1.0f && fabsf (q[1]) <= 1.0f && fabsf (q[2]) <= 1.0f;
	if (one->round == 1u)
		return fabsf (q[1]) <= 1.0f && q[0] * q[0] + q[2] * q[2] <= 1.0f;
	return q[0] * q[0] + q[1] * q[1] + q[2] * q[2] <= 1.0f;
}

/* Which cells are solid: those whose middle is in something, and those that no air gets to.  Gas
 * that is let out where it cannot leave would drive the pressure there without end. */
static void
look_at_solids (LrgFlame *self)
{
	const gint         *n = self->n;
	const gsize         stride[3] = { 1u, (gsize) n[0], (gsize) n[0] * (gsize) n[1] };
	g_autofree gfloat  *solid = g_new (gfloat, self->total);
	g_autoptr(GArray)   queue = g_array_new (FALSE, FALSE, sizeof (guint32));
	guint               i, k;
	gsize               at;
	guint               head;

	/* 1: not reached yet; 2: in something */
	memset (self->shut, 1, self->total);
	for (i = 0; i < self->solids->len; i++)
	{
		const FlameSolid *one = &g_array_index (self->solids, FlameSolid, i);
		gint              lo[3], hi[3], c[3];

		for (k = 0; k < 3; k++)
		{
			lo[k] = CLAMP ((gint) floorf ((one->low[k] - self->corner[k]) / self->h), 0, n[k] - 1);
			hi[k] = CLAMP ((gint) ceilf ((one->high[k] - self->corner[k]) / self->h), 0, n[k] - 1);
		}
		for (c[2] = lo[2]; c[2] <= hi[2]; c[2]++)
			for (c[1] = lo[1]; c[1] <= hi[1]; c[1]++)
				for (c[0] = lo[0]; c[0] <= hi[0]; c[0]++)
					if (is_in (self, one, c))
						self->shut[(gsize) c[0] + stride[1] * (gsize) c[1] + stride[2] * (gsize) c[2]] = 2;
	}
	/* air comes in from the sides and the top */
	for (at = 0; at < self->total; at++)
	{
		const gint c[3] = { (gint) (at % stride[1]), (gint) (at / stride[1]) % n[1], (gint) (at / stride[2]) };

		if (c[1] == 0)
			self->shut[at] = 2;
		else if (c[0] == 0 || c[2] == 0 || c[0] == n[0] - 1 || c[1] == n[1] - 1 || c[2] == n[2] - 1)
		{
			const guint32 cell = (guint32) at;

			self->shut[at] = 0;
			g_array_append_val (queue, cell);
		}
	}
	for (head = 0; head < queue->len; head++)
	{
		const guint32 cell = g_array_index (queue, guint32, head);
		const gint    c[3] = { (gint) (cell % stride[1]), (gint) (cell / stride[1]) % n[1], (gint) (cell / stride[2]) };

		for (k = 0; k < 6u; k++)
		{
			const guint   axis = k % 3u;
			const gint    to = c[axis] + (k < 3u ? 1 : -1);
			const guint32 next = k < 3u ? cell + (guint32) stride[axis] : cell - (guint32) stride[axis];

			if (to < 0 || to >= n[axis] || self->shut[next] != 1)
				continue;
			self->shut[next] = 0;
			g_array_append_val (queue, next);
		}
	}
	for (at = 0; at < self->total; at++)
		solid[at] = self->shut[at] != 0 ? 1.0f : 0.0f;
	lrg_gpu_texture3d_write (self->solid, solid, sizeof *solid * self->total);
	for (i = 0; i < self->burners->len; i++)
		g_array_index (self->burners, FlameBurner, i).volume = 0.0;
	self->solids_new = FALSE;
}

/* What each face lets through, on all levels: by the gas that is there now. */
static void
look_at_faces (LrgFlame *self)
{
	guint i;

	lrg_gpu_texture3d_bind_sampler (self->solid, 5);
	lrg_gpu_buffer_bind (self->m, 2);
	run (self, P_FACES);
	for (i = 1; i < self->n_levels; i++)
	{
		lrg_gpu_program_set_ints (self->program[P_COARSER], "u_fine", self->size[i - 1u], 3);
		lrg_gpu_program_set_int (self->program[P_COARSER], "u_from", self->offset[i - 1u]);
		lrg_gpu_program_set_int (self->program[P_COARSER], "u_to", self->offset[i]);
		run_on (self, P_COARSER, self->size[i]);
	}
}

static void
smooth (LrgFlame *self,
        guint     level,
        gint      color)
{
	lrg_gpu_program_set_int (self->program[P_SMOOTH], "u_from", self->offset[level]);
	lrg_gpu_program_set_int (self->program[P_SMOOTH], "u_color", color);
	run_on (self, P_SMOOTH, self->size[level]);
}

/* One V-cycle from what the pressure is. */
static void
cycle (LrgFlame *self)
{
	guint l, i;

	for (l = 0; l + 1u < self->n_levels; l++)
	{
		const gint *next = self->size[l + 1u];

		for (i = 0; i < 4u; i++)
			smooth (self, l, (gint) (i & 1u));
		lrg_gpu_program_set_ints (self->program[P_RESTRICT], "u_n", self->size[l], 3);
		lrg_gpu_program_set_ints (self->program[P_RESTRICT], "u_next", next, 3);
		lrg_gpu_program_set_int (self->program[P_RESTRICT], "u_from", self->offset[l]);
		lrg_gpu_program_set_int (self->program[P_RESTRICT], "u_to", self->offset[l + 1u]);
		lrg_gpu_compute_dispatch (self->compute, self->program[P_RESTRICT], ((guint) next[0] + 3u) / 4u, ((guint) next[1] + 3u) / 4u, ((guint) next[2] + 3u) / 4u);
		lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_STORAGE);
	}
	for (i = 0; i < 12u; i++)
		smooth (self, l, (gint) (i & 1u));
	for (; l > 0; l--)
	{
		lrg_gpu_program_set_ints (self->program[P_PROLONG], "u_next", self->size[l], 3);
		lrg_gpu_program_set_int (self->program[P_PROLONG], "u_from", self->offset[l - 1u]);
		lrg_gpu_program_set_int (self->program[P_PROLONG], "u_to", self->offset[l]);
		run_on (self, P_PROLONG, self->size[l - 1u]);
		for (i = 0; i < 4u; i++)
			smooth (self, l - 1u, (gint) (i & 1u));
	}
}

/* Cells that a ball at @at of radius @r gives to, each by how near its middle it is; not those
 * below the floor, outside and in something. */
static gdouble
count_ball (LrgFlame     *self,
            const gfloat *at,
            gfloat        r)
{
	gdouble sum = 0.0;
	gint    c[3], lo[3], hi[3];
	guint   k;

	for (k = 0; k < 3; k++)
	{
		lo[k] = MAX ((gint) floorf (at[k] - r), 1);
		hi[k] = MIN ((gint) ceilf (at[k] + r), self->n[k] - 2);
	}
	for (c[2] = lo[2]; c[2] <= hi[2]; c[2]++)
		for (c[1] = lo[1]; c[1] <= hi[1]; c[1]++)
			for (c[0] = lo[0]; c[0] <= hi[0]; c[0]++)
			{
				gdouble square = 0.0;

				for (k = 0; k < 3; k++)
					square += (gdouble) ((gfloat) c[k] + 0.5f - at[k]) * (gdouble) ((gfloat) c[k] + 0.5f - at[k]);
				if (square < (gdouble) (r * r) && self->shut[(gsize) c[0] + (gsize) self->n[0] * ((gsize) c[1] + (gsize) self->n[1] * (gsize) c[2])] == 0)
					sum += 1.0 - square / (gdouble) (r * r);
			}
	return sum;
}

/* All that gives gas or pushes, in cells.  Returns how many; *@bursts of them, the last ones,
 * push. */
static guint
pack_burners (LrgFlame *self,
              guint    *bursts)
{
	gfloat packed[FLAME_BURNERS][12];
	guint  n = 0, i, k;

	*bursts = MIN (self->pushes->len, 16u);
	memset (packed, 0, sizeof packed);
	for (i = 0; i < self->burners->len && n + *bursts < FLAME_BURNERS; i++)
	{
		FlameBurner       *one = &g_array_index (self->burners, FlameBurner, i);
		gfloat            *to = packed[n];
		gdouble            volume;

		for (k = 0; k < 3; k++)
		{
			to[k] = (one->point[k] - self->corner[k]) / self->h;
			to[4 + k] = one->velocity[k];
		}
		if (!(one->volume > 0.0))
		{
			guint tries;

			/* cells that it is spread over: never less than a few, and round what it is in */
			one->wide = MAX (one->radius / self->h, 1.3f);
			for (tries = 0; tries < 8u; tries++, one->wide += 0.7f)
			{
				one->volume = count_ball (self, to, one->wide);
				if (one->volume >= 1.5)
					break;
			}
			one->volume *= (gdouble) (self->h * self->h * self->h);
			if (!(one->volume > 0.0))
				continue;
		}
		volume = one->volume;
		to[3] = one->wide;
		to[7] = one->blows ? 1.0f : 0.0f;
		/* gas as warm as what gives it off: light enough to leave it */
		to[8] = (gfloat) (one->rate / (AIR_DENSE * volume));
		to[10] = self->unlit ? 5.0f : 250.0f;
		/* smoke that comes without a fire is luke-warm when it is out of its tin (a guess) */
		if (!(self->fuel.heat > 0.0))
		{
			to[10] = 14.0f;
			to[11] = (gfloat) self->fuel.smoke;
		}
		n++;
	}
	/* the air that a bullet takes along, once: half rho A Cd v for each metre of its way, shared by a
	 * cell across; 0.3 and 700 m/s stand for all of them */
	for (i = 0; i < self->threads->len; i++)
	{
		SmokeThread *one = &g_array_index (self->threads, SmokeThread, i);
		const gfloat much = MIN (0.5f * 0.3f * (gfloat) G_PI * one->radius * one->radius * 700.0f / (self->h * self->h), 4.0f);
		gfloat       way[3], length = 0.0f;
		guint        j;

		if (one->dragged || n + *bursts + 8u > FLAME_BURNERS)
			continue;
		one->dragged = TRUE;
		for (k = 0; k < 3; k++)
		{
			way[k] = one->to[k] - one->from[k];
			length += way[k] * way[k];
		}
		length = sqrtf (MAX (length, 1e-8f));
		for (j = 0; j < 8u; j++, n++)
		{
			for (k = 0; k < 3; k++)
			{
				packed[n][k] = (one->from[k] + way[k] * ((gfloat) j + 0.5f) / 8.0f - self->corner[k]) / self->h;
				packed[n][4 + k] = way[k] / length * much;
			}
			packed[n][3] = MAX (0.5f * length / 8.0f / self->h, 1.2f) > 2.5f ? 2.5f : MAX (0.5f * length / 8.0f / self->h, 1.2f);
			packed[n][7] = 1.0f;
			packed[n][10] = 250.0f;
		}
	}
	for (i = 0; i < *bursts; i++, n++)
	{
		const FlamePush *one = &g_array_index (self->pushes, FlamePush, i);
		const gfloat     r = MAX (one->radius / self->h, 1.5f);
		gdouble          volume;

		for (k = 0; k < 3; k++)
			packed[n][k] = (one->point[k] - self->corner[k]) / self->h;
		volume = MAX (count_ball (self, packed[n], r), 1.0) * (gdouble) (self->h * self->h * self->h);
		packed[n][3] = r;
		packed[n][4] = one->speed;
		packed[n][9] = (gfloat) MIN (one->joules / (AIR_DENSE * AIR_CP * volume), 2000.0);
	}
	g_array_set_size (self->pushes, 0);
	if (n > 0)
		lrg_gpu_buffer_write (self->givers, 0, packed, n * sizeof packed[0]);
	return n;
}

/* What the card has added up in each layer. */
static void
take_layers (LrgFlame *self,
             GBytes   *bytes)
{
	const guint32 *l = bytes != NULL ? g_bytes_get_data (bytes, NULL) : NULL;
	const gdouble  cube = (gdouble) self->h * (gdouble) self->h * (gdouble) self->h;
	const gdouble  face = (gdouble) self->h * (gdouble) self->h;
	gdouble        heat = 0.0, light = 0.0, sum[3] = { 0.0, 0.0, 0.0 }, soot = 0.0, warm = 0.0, rises = 0.0, top = 0.0, out[3] = { 0.0, 0.0, 0.0 }, all = 0.0;
	gint           y, high = 0;

	if (l == NULL || g_bytes_get_size (bytes) < 40u * (gsize) self->n[1])
		return;
	for (y = 0; y < self->n[1]; y++, l += 10)
	{
		heat += 0.125 * l[0];
		light += l[1];
		sum[0] += l[2];
		sum[1] += (gdouble) l[1] * y;
		sum[2] += l[3];
		if (l[4] > 0)
			high = y + 1;
		soot += 1.0e-5 * l[5];
		warm += l[6];
		rises += (gdouble) l[6] * y;
		if (y >= self->n[1] - 2)
			top += l[6];
		out[0] += l[7];
		out[1] += (gdouble) l[9] * y;
		out[2] += l[8];
		all += l[9];
	}
	self->state.watts = heat * cube * AIR_DENSE * AIR_CP;
	self->state.height = high * (gdouble) self->h;
	self->state.smoke = soot * face * AIR_DENSE;
	self->state.out_watts = warm * face * AIR_DENSE * AIR_CP;
	self->state.out_height = warm > 0.0 ? (rises / warm + 0.5) * (gdouble) self->h : 0.0;
	self->state.out_top = warm > 0.0 ? top / warm : 0.0;
	for (y = 0; y < 3 && all > 0.0; y++)
		self->state.out_middle[y] = (gdouble) self->layers_corner[y] + (out[y] / all + 0.5) * (gdouble) self->h;
	if (light > 0.0)
	{
		self->state.middle[0] = (gdouble) self->layers_corner[0] + (sum[0] / light + 0.5) * (gdouble) self->h;
		self->state.middle[1] = (gdouble) self->layers_corner[1] + (sum[1] / light + 0.5) * (gdouble) self->h;
		self->state.middle[2] = (gdouble) self->layers_corner[2] + (sum[2] / light + 0.5) * (gdouble) self->h;
	}
}

static void
begin_fields (LrgFlame *self)
{
	g_autofree gfloat *air = g_new0 (gfloat, 4u * self->total);
	gsize              i;

	for (i = 0; i < self->total; i++)
		air[4u * i] = air[4u * i + 2u] = 1.0f;
	lrg_gpu_texture3d_write (self->s, air, 16u * self->total);
	for (i = 0; i < self->total; i++)
	{
		const gint   y = (gint) (i / (gsize) self->n[0]) % self->n[1];
		const gfloat by = y > 0 ? powf (CLAMP (((gfloat) y + 0.5f) * self->h / 2.0f, 0.02f, 4.0f), 0.16f) : 0.0f;

		air[4u * i] = self->wind[0] * by;
		air[4u * i + 1u] = 0.0f;
		air[4u * i + 2u] = self->wind[2] * by;
	}
	lrg_gpu_texture3d_write (self->v, air, 16u * self->total);
	memcpy (self->wind_was, self->wind, sizeof self->wind);
	self->fresh = FALSE;
}

static void
clear_holes (LrgFlame *self,
             gfloat    dt)
{
	LrgGpuProgram *program = self->program[P_CLEAR];
	guint          i, k;

	for (i = self->holes->len; i-- > 0u;)
	{
		FlameHole   *hole = &g_array_index (self->holes, FlameHole, i);
		const gfloat was = hole->age / hole->lasts, now = MIN (hole->age + dt, hole->lasts) / hole->lasts;
		gfloat       at[4];

		for (k = 0; k < 3; k++)
			at[k] = (hole->point[k] - self->corner[k]) / self->h;
		/* a blast is fast at first: its front goes by the root of the time */
		at[3] = hole->radius / self->h * sqrtf (now);
		lrg_gpu_program_set_floats (program, "u_hole", at, 4);
		lrg_gpu_program_set_float (program, "u_was", hole->radius / self->h * sqrtf (was));
		lrg_gpu_program_set_float (program, "u_keeps", powf (hole->keeps, now - was));
		lrg_gpu_texture3d_bind_sampler (self->s, 2);
		lrg_gpu_texture3d_bind_sampler (self->solid, 5);
		lrg_gpu_texture3d_bind_image (self->q, 0, TRUE);
		run (self, P_CLEAR);
		swap (&self->s, &self->q);
		hole->age += dt;
		if (hole->age >= hole->lasts)
			g_array_remove_index (self->holes, i);
	}
}

static void
step_once (LrgFlame *self,
           gfloat    dt,
           guint     n_burners,
           guint     bursts,
           gboolean  first)
{
	const gfloat mixes = 0.015f;       /* of the square of a cell: more smears the puffs away that draw the air in */
	gfloat       gust[3];
	guint        i, k;

	for (i = 0; i < N_PROGRAMS; i++)
	{
		lrg_gpu_program_set_float (self->program[i], "u_h", self->h);
		lrg_gpu_program_set_float (self->program[i], "u_dt", dt);
	}
	for (k = 0; k < 3; k++)
	{
		gust[k] = self->wind[k] - self->wind_was[k];
		self->wind_was[k] = self->wind[k];
	}

	clear_holes (self, dt);
	/* the gas goes along with the flow */
	lrg_gpu_texture3d_bind_sampler (self->v, 0);
	lrg_gpu_texture3d_bind_sampler (self->s, 2);
	lrg_gpu_texture3d_bind_image (self->r, 0, TRUE);
	run (self, P_CARRY_S);
	lrg_gpu_texture3d_bind_sampler (self->r, 3);
	lrg_gpu_texture3d_bind_image (self->q, 0, TRUE);
	run (self, P_BACK_S);

	/* and burns; g keeps how fast it turned in the step before */
	lrg_gpu_buffer_bind (self->givers, 7);
	lrg_gpu_texture3d_bind_sampler (self->q, 2);
	lrg_gpu_texture3d_bind_sampler (self->x, 4);
	lrg_gpu_texture3d_bind_sampler (self->solid, 5);
	lrg_gpu_texture3d_bind_image (self->s, 0, TRUE);
	lrg_gpu_texture3d_bind_image (self->g, 1, TRUE);
	lrg_gpu_program_set_int (self->program[P_REACT], "u_burners", (gint) n_burners);
	lrg_gpu_program_set_float (self->program[P_REACT], "u_rich", (gfloat) (self->fuel.heat / AIR_HEAT));
	lrg_gpu_program_set_float (self->program[P_REACT], "u_hottest", (gfloat) (AIR_HEAT / AIR_CP));
	lrg_gpu_program_set_float (self->program[P_REACT], "u_shines", 0.32f);
	lrg_gpu_program_set_float (self->program[P_REACT], "u_soot", self->fuel.heat > 0.0 ? (gfloat) (self->fuel.smoke * AIR_HEAT / self->fuel.heat) : 0.0f);
	lrg_gpu_program_set_float (self->program[P_REACT], "u_glow", (gfloat) self->fuel.glow);
	lrg_gpu_program_set_float (self->program[P_REACT], "u_mixes", mixes);
	lrg_gpu_program_set_int (self->program[P_REACT], "u_lit", self->unlit ? 0 : self->spreads > 0.0f ? 2 : 1);
	/* oil and gas together weigh some eight times what the air in their place does */
	lrg_gpu_program_set_float (self->program[P_PUSH], "u_heavy", self->fuel.mist > 0.0 ? (gfloat) (0.87 * AIR_HEAT / MAX (self->fuel.heat, 1e5)) : 0.0f);
	lrg_gpu_program_set_float (self->program[P_PUSH], "u_mixes", mixes);
	run (self, P_REACT);

	/* the flow goes along with itself */
	lrg_gpu_texture3d_bind_image (self->w, 0, TRUE);
	run (self, P_CARRY_V);
	lrg_gpu_texture3d_bind_sampler (self->w, 1);
	lrg_gpu_texture3d_bind_image (self->x, 0, TRUE);
	run (self, P_BACK_V);
	swap (&self->v, &self->x);
	lrg_gpu_texture3d_bind_sampler (self->v, 0);
	lrg_gpu_texture3d_bind_image (self->w, 0, TRUE);
	run (self, P_CURL);
	lrg_gpu_texture3d_bind_sampler (self->w, 1);
	lrg_gpu_texture3d_bind_sampler (self->s, 2);
	lrg_gpu_texture3d_bind_image (self->x, 0, TRUE);
	lrg_gpu_program_set_int (self->program[P_PUSH], "u_burners", (gint) n_burners);
	lrg_gpu_program_set_int (self->program[P_PUSH], "u_bursts", (gint) bursts);
	lrg_gpu_program_set_float (self->program[P_PUSH], "u_swirl", 0.8f);
	lrg_gpu_program_set_floats (self->program[P_PUSH], "u_gust", gust, 3);
	lrg_gpu_program_set_float (self->program[P_PUSH], "u_time", (gfloat) fmod (self->time, 3600.0));
	lrg_gpu_program_set_float (self->program[P_PUSH], "u_stirs", STIRS_CALM + STIRS_WIND * hypotf (self->wind[0], self->wind[2]));
	lrg_gpu_program_set_floats (self->program[P_PUSH], "u_wind", self->wind, 3);
	run (self, P_PUSH);
	swap (&self->v, &self->x);

	/* what swells gets out, and nothing piles up */
	lrg_gpu_texture3d_bind_sampler (self->v, 0);
	lrg_gpu_texture3d_bind_sampler (self->g, 4);
	look_at_faces (self);
	lrg_gpu_buffer_bind (self->p, 0);
	lrg_gpu_buffer_bind (self->b, 1);
	run (self, P_OUTFLOW);
	cycle (self);
	if (first)
		cycle (self);
	lrg_gpu_texture3d_bind_image (self->x, 0, TRUE);
	run (self, P_CORRECT);
	swap (&self->v, &self->x);
	/* x is free: how fast it turns, for the next step */
	lrg_gpu_texture3d_bind_sampler (self->w, 1);
	swap (&self->x, &self->w);
}

void
lrg_flame_move (LrgFlame   *self,
                const gint *cells)
{
	static const gfloat air[4] = { 1.0f, 0.0f, 1.0f, 0.0f }, none[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	const gfloat        wind[4] = { self->wind[0], 0.0f, self->wind[2], 0.0f };
	LrgGpuProgram      *program;
	guint               i, k;

	g_return_if_fail (LRG_IS_FLAME (self));
	g_return_if_fail (cells != NULL);
	if (cells[0] == 0 && cells[1] == 0 && cells[2] == 0)
		return;
	if (!self->fresh)
	{
		if (!lrg_gpu_compute_make_current (self->compute))
			return;
		program = self->program[P_SHIFT];
		lrg_gpu_program_set_float (program, "u_h", self->h);
		lrg_gpu_program_set_ints (program, "u_by", cells, 3);
		for (i = 0; i < 4u; i++)
		{
			LrgGpuTexture3D **field = i == 0 ? &self->s : i == 1 ? &self->v : i == 2 ? &self->g : &self->x;

			lrg_gpu_program_set_floats (program, "u_fill", i == 0 ? air : i == 1 ? wind : none, 4);
			lrg_gpu_program_set_int (program, "u_flow", i == 1 ? 1 : 0);
			lrg_gpu_texture3d_bind_sampler (*field, 2);
			lrg_gpu_texture3d_bind_image (self->q, 0, TRUE);
			run (self, P_SHIFT);
			swap (field, &self->q);
		}
	}
	for (k = 0; k < 3; k++)
		self->corner[k] += (gfloat) cells[k] * self->h;
	for (i = 0; i < self->burners->len; i++)
		g_array_index (self->burners, FlameBurner, i).volume = 0.0;
	self->solids_new = TRUE;
}

void
lrg_flame_step (LrgFlame *self,
                gfloat    dt)
{
	guint n, bursts;

	g_return_if_fail (LRG_IS_FLAME (self));
	if (!(dt > 0.0f) || !isfinite (dt) || !lrg_gpu_compute_make_current (self->compute))
		return;
	dt = MIN (dt, 0.1f);
	lrg_gpu_compute_begin_timer (self->compute, "flame");
	if (self->fresh)
		begin_fields (self);
	if (self->solids_new)
		look_at_solids (self);
	n = pack_burners (self, &bursts);
	step_once (self, dt, n, bursts, bursts > 0 || self->count < 4u);
	_lrg_smoke_threads_step (self->threads, self->wind, dt);
	self->spreads = MAX (self->spreads - dt, 0.0f);
	self->time += (gdouble) dt;
	self->count++;

	if (self->layers_later != NULL && (self->offline || lrg_gpu_readback_is_ready (self->layers_later)))
	{
		take_layers (self, lrg_gpu_readback_get_bytes (self->layers_later));
		g_clear_object (&self->layers_later);
	}
	if (self->layers_later == NULL)
	{
		lrg_gpu_buffer_clear (self->layers);
		lrg_gpu_texture3d_bind_sampler (self->v, 0);
		lrg_gpu_texture3d_bind_sampler (self->s, 2);
		lrg_gpu_texture3d_bind_sampler (self->g, 4);
		lrg_gpu_buffer_bind (self->layers, 1);
		run (self, P_LAYERS);
		lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_TRANSFER);
		/* the box may go on until it is read */
		memcpy (self->layers_corner, self->corner, sizeof self->corner);
		self->layers_later = lrg_gpu_buffer_read_later (self->layers, 0, 40u * (gsize) self->n[1]);
	}
	lrg_gpu_compute_end_timer (self->compute, "flame");
	if (self->offline)
		lrg_gpu_compute_flush (self->compute);
}

void
lrg_flame_get_state (LrgFlame      *self,
                     LrgFlameState *out)
{
	g_return_if_fail (LRG_IS_FLAME (self));
	g_return_if_fail (out != NULL);
	*out = self->state;
}

gfloat *
lrg_flame_read (LrgFlame *self,
                guint    *n_cells)
{
	gfloat *out;
	guint   k;

	g_return_val_if_fail (LRG_IS_FLAME (self), NULL);
	g_return_val_if_fail (n_cells != NULL, NULL);
	for (k = 0; k < 3; k++)
		n_cells[k] = (guint) self->n[k];
	out = g_new0 (gfloat, 7u * self->total);
	if (self->fresh || !lrg_gpu_compute_make_current (self->compute))
		return out;
	lrg_gpu_texture3d_bind_sampler (self->v, 0);
	lrg_gpu_texture3d_bind_sampler (self->s, 2);
	lrg_gpu_buffer_bind (self->out, 1);
	run (self, P_READ);
	lrg_gpu_compute_barrier (self->compute, LRG_GPU_BARRIER_TRANSFER);
	(void) lrg_gpu_buffer_read (self->out, 0, 28u * self->total, out);
	return out;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_flame_finalize (GObject *object)
{
	LrgFlame *self = LRG_FLAME (object);

	_lrg_flame_draw_free (self);
	g_clear_pointer (&self->programs, _lrg_flame_programs_unref);
	g_clear_object (&self->v);
	g_clear_object (&self->w);
	g_clear_object (&self->x);
	g_clear_object (&self->s);
	g_clear_object (&self->r);
	g_clear_object (&self->q);
	g_clear_object (&self->g);
	g_clear_object (&self->solid);
	g_clear_object (&self->p);
	g_clear_object (&self->b);
	g_clear_object (&self->m);
	g_clear_object (&self->givers);
	g_clear_object (&self->layers);
	g_clear_object (&self->out);
	g_clear_object (&self->layers_later);
	g_clear_object (&self->compute);
	g_array_unref (self->burners);
	g_array_unref (self->solids);
	g_free (self->shut);
	g_array_unref (self->pushes);
	g_array_unref (self->holes);
	g_array_unref (self->threads);
	G_OBJECT_CLASS (lrg_flame_parent_class)->finalize (object);
}

static void
lrg_flame_class_init (LrgFlameClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_flame_finalize;
}

static void
lrg_flame_init (LrgFlame *self)
{
	self->burners = g_array_new (FALSE, FALSE, sizeof (FlameBurner));
	self->solids = g_array_new (FALSE, FALSE, sizeof (FlameSolid));
	self->pushes = g_array_new (FALSE, FALSE, sizeof (FlamePush));
	self->holes = g_array_new (FALSE, FALSE, sizeof (FlameHole));
	self->threads = _lrg_smoke_threads_new ();
	lrg_flame_fuel_init (&self->fuel, LRG_FLAME_KIND_WOOD);
	self->brightness = 1.0f;
	self->detail = 0.7f;
	self->steps = 96;
	self->coarse = 2;
}
