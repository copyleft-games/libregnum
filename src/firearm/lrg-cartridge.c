/* lrg-cartridge.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The inside of a barrel in one lump: gas of one pressure and one temperature behind a
 * bullet.  The charge turns into gas the faster the higher the pressure is (Vieille), the gas
 * has a volume of its own (Noble and Abel), gives work to the bullet and to itself, and heat
 * to the wall (Nordheim, Soodak and Nordheim).  Two numbers of the charge are not published:
 * how quickly it burns, and whether it burns faster or slower as it goes on.  They are looked
 * for until the test barrel of the cartridge has the pressure and the speed that are.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-data-folders-private.h"
#include "../core/lrg-detmath-private.h"
#include "../graphics/lrg-terrain-asset-private.h"
#include "lrg-cartridge-private.h"

#define ENERGY    (1.0e6)     /* J/kg, the force of smokeless powder: 0.95 to 1.15 */
#define FLAME     (2900.0)    /* K, as it burns */
#define GAMMA     (1.24)      /* of the gas */
#define COVOLUME  (1.0e-3)    /* m3/kg */
#define SOLID     (1600.0)    /* kg/m3 of what has not burnt yet */
#define VIEILLE   (0.85)      /* how the burning goes with the pressure */
#define LIT       (0.008)     /* of the charge burns with the primer; a guess */
#define ENDS      (0.12)      /* the last grains are small: a guess */
#define RUBS      (0.10)      /* of the pressure it takes to press a bullet in, it takes to keep it going; a guess */
#define HOLDS     (0.12)      /* of that the case holds it with; a guess */
#define WARMS     (0.42)      /* of what a rough tube would take: so that a carbine is at 740 degrees after some 540 rounds without a pause, as it was measured */
#define SPINS     (0.02)      /* of the energy of a bullet is spin and is lost in turning it */
#define STEP      (1.0e-6)    /* s */
#define LONGEST   (0.02)      /* s */
#define COLD      (300.0)     /* K */

typedef struct
{
	gdouble quick;      /* 1/s at 100 MPa */
	gdouble grows;      /* how much faster it burns at the end */
} Burn;

struct _LrgCartridge
{
	GObject          parent_instance;
	gchar           *name;
	LrgCartridgeSpec spec;
	Burn             burn;
	LrgProjectile   *projectile;
};

G_DEFINE_FINAL_TYPE (LrgCartridge, lrg_cartridge, G_TYPE_OBJECT)

G_DEFINE_QUARK (lrg-firearm-error-quark, lrg_firearm_error)

GType
lrg_cartridge_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_CARTRIDGE_KIND_9X19, "LRG_CARTRIDGE_KIND_9X19", "9x19" },
			{ LRG_CARTRIDGE_KIND_45_ACP, "LRG_CARTRIDGE_KIND_45_ACP", "45-acp" },
			{ LRG_CARTRIDGE_KIND_357_MAGNUM, "LRG_CARTRIDGE_KIND_357_MAGNUM", "357-magnum" },
			{ LRG_CARTRIDGE_KIND_5_56X45, "LRG_CARTRIDGE_KIND_5_56X45", "5-56x45" },
			{ LRG_CARTRIDGE_KIND_7_62X51, "LRG_CARTRIDGE_KIND_7_62X51", "7-62x51" },
			{ LRG_CARTRIDGE_KIND_12_GAUGE, "LRG_CARTRIDGE_KIND_12_GAUGE", "12-gauge" },
			{ LRG_CARTRIDGE_KIND_50_BMG, "LRG_CARTRIDGE_KIND_50_BMG", "50-bmg" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgCartridgeKind", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

GType
lrg_cartridge_rim_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_CARTRIDGE_RIM_NONE, "LRG_CARTRIDGE_RIM_NONE", "none" },
			{ LRG_CARTRIDGE_RIM_WIDE, "LRG_CARTRIDGE_RIM_WIDE", "wide" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgCartridgeRim", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

/* ==========================================================================
 * What it is like
 * ========================================================================== */

void
lrg_cartridge_spec_init (LrgCartridgeSpec *spec,
                         LrgCartridgeKind  kind)
{
	/* Sizes, pressures and speeds as C.I.P., SAAMI and the armies publish them, pressures a
	 * little below the highest that is allowed, as cartridges are made; room and gas are
	 * fitted to them.  How much charges vary is a guess after the deviations of speeds that
	 * chronographs show for ammunition of factories, some 3 to 6 m/s. */
	static const LrgCartridgeSpec known[] = {
		/* bore bullet pellets seated case: length width mass rim | room gas pressure speed barrel grip varies */
		{ 9.02e-3, 7.45e-3, 1, 5.5e-3, 19.15e-3, 9.9e-3, 4.0e-3, LRG_CARTRIDGE_RIM_NONE, 0.57e-6, 0.40e-3, 220e6, 370.0, 0.105, 18e6, 0.012 },
		{ 11.48e-3, 14.9e-3, 1, 7.0e-3, 22.8e-3, 12.0e-3, 5.7e-3, LRG_CARTRIDGE_RIM_NONE, 0.93e-6, 0.33e-3, 125e6, 255.0, 0.127, 8e6, 0.012 },
		{ 9.07e-3, 10.2e-3, 1, 8.5e-3, 32.8e-3, 9.6e-3, 5.1e-3, LRG_CARTRIDGE_RIM_WIDE, 1.05e-6, 0.95e-3, 235e6, 378.0, 0.125, 18e6, 0.012 },
		{ 5.69e-3, 4.0e-3, 1, 5.0e-3, 44.7e-3, 9.55e-3, 6.1e-3, LRG_CARTRIDGE_RIM_NONE, 1.75e-6, 1.70e-3, 370e6, 930.0, 0.508, 35e6, 0.012 },
		{ 7.82e-3, 9.5e-3, 1, 7.5e-3, 51.2e-3, 11.9e-3, 11.0e-3, LRG_CARTRIDGE_RIM_NONE, 3.25e-6, 2.95e-3, 360e6, 840.0, 0.600, 35e6, 0.012 },
		{ 18.5e-3, 34.0e-3, 9, 45.0e-3, 70.0e-3, 20.6e-3, 7.5e-3, LRG_CARTRIDGE_RIM_WIDE, 3.40e-6, 1.85e-3, 72e6, 400.0, 0.470, 3e6, 0.012 },
		{ 12.95e-3, 42.8e-3, 1, 15.0e-3, 99.3e-3, 20.4e-3, 55.0e-3, LRG_CARTRIDGE_RIM_NONE, 17.5e-6, 15.2e-3, 370e6, 887.0, 1.140, 35e6, 0.012 },
	};

	g_return_if_fail (spec != NULL);
	*spec = known[CLAMP ((gint) kind, 0, (gint) G_N_ELEMENTS (known) - 1)];
}

/* The numbers of a spec by name, and between what they have to be. */
static const struct { const gchar *name; gsize offset; gdouble least; gdouble most; } numbers[] = {
	{ "bore", G_STRUCT_OFFSET (LrgCartridgeSpec, bore), 2e-3, 0.05 },
	{ "bullet-mass", G_STRUCT_OFFSET (LrgCartridgeSpec, bullet_mass), 1e-4, 1.0 },
	{ "seated", G_STRUCT_OFFSET (LrgCartridgeSpec, seated), 0.0, 0.2 },
	{ "case-length", G_STRUCT_OFFSET (LrgCartridgeSpec, case_length), 5e-3, 0.4 },
	{ "case-width", G_STRUCT_OFFSET (LrgCartridgeSpec, case_width), 3e-3, 0.1 },
	{ "case-mass", G_STRUCT_OFFSET (LrgCartridgeSpec, case_mass), 1e-4, 1.0 },
	{ "room", G_STRUCT_OFFSET (LrgCartridgeSpec, room), 1e-8, 1e-3 },
	{ "gas", G_STRUCT_OFFSET (LrgCartridgeSpec, gas), 1e-6, 0.5 },
	{ "pressure", G_STRUCT_OFFSET (LrgCartridgeSpec, pressure), 1e6, 700e6 },
	{ "speed", G_STRUCT_OFFSET (LrgCartridgeSpec, speed), 30.0, 2000.0 },
	{ "barrel", G_STRUCT_OFFSET (LrgCartridgeSpec, barrel), 0.02, 5.0 },
	{ "grip", G_STRUCT_OFFSET (LrgCartridgeSpec, grip), 0.0, 100e6 },
	{ "varies", G_STRUCT_OFFSET (LrgCartridgeSpec, varies), 0.0, 0.2 }
};

gboolean
lrg_cartridge_spec_check (const LrgCartridgeSpec  *spec,
                          GError                 **error)
{
	guint i;

	g_return_val_if_fail (spec != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	for (i = 0; i < G_N_ELEMENTS (numbers); i++)
	{
		const gdouble value = G_STRUCT_MEMBER (gdouble, spec, numbers[i].offset);

		if (value >= numbers[i].least && value <= numbers[i].most)
			continue;
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC, "%s of a cartridge is %g, not within %g and %g", numbers[i].name, value,
		             numbers[i].least, numbers[i].most);
		return FALSE;
	}
	if (spec->n_pellets < 1u || spec->n_pellets > 1000u)
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC, "a cartridge has 1 to 1000 pellets, not %u", spec->n_pellets);
		return FALSE;
	}
	if ((gint) spec->rim < LRG_CARTRIDGE_RIM_NONE || (gint) spec->rim > LRG_CARTRIDGE_RIM_WIDE)
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC, "there is no rim %d", (gint) spec->rim);
		return FALSE;
	}
	if (spec->gas / SOLID >= 0.95 * spec->room)
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC, "%g kg do not go into %g m3", spec->gas, spec->room);
		return FALSE;
	}
	if (spec->barrel <= spec->case_length + 1e-3 || spec->seated >= spec->case_length)
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC, "a barrel of %g m is no longer than the case, or the bullet of %g m is in it whole",
		             spec->barrel, spec->seated);
		return FALSE;
	}
	return TRUE;
}

/* ==========================================================================
 * A shot
 * ========================================================================== */

void
lrg_interior_setup_init (LrgInteriorSetup *setup,
                         gdouble           barrel)
{
	g_return_if_fail (setup != NULL);
	memset (setup, 0, sizeof *setup);
	setup->barrel = barrel;
	setup->strength = 1.0;
	setup->wall = COLD;
}

/* Pa that hold a bullet back when it has gone @x: the case lets go of it easily, the rifling
 * is cut into it over half its width, and from then on it only rubs. */
static gdouble
find_grip (const LrgCartridgeSpec *spec,
           gdouble                 rubs,
           gdouble                 x)
{
	const gdouble by = x / spec->bore;

	if (by < 0.5)
		return MAX (spec->grip * (HOLDS + (1.0 - HOLDS) * by / 0.5), rubs);
	return by < 1.5 ? MAX (spec->grip * (1.5 - by), rubs) : rubs;
}

/* Burns it and pushes the bullet.  @curve gets a point for every step, when it is there. */
static void
fire (const LrgCartridgeSpec *spec,
      const Burn             *burn,
      const LrgInteriorSetup *setup,
      LrgInteriorShot        *out,
      GArray                 *curve)
{
	const gdouble across = 0.25 * G_PI * spec->bore * spec->bore;
	const gdouble charge = spec->gas * CLAMP (setup->strength, 0.0, 2.0);
	const gdouble from = spec->case_length - spec->seated;
	const gdouble way = MAX (setup->barrel - from, 1e-4);
	const gdouble mass = spec->bullet_mass + MAX (setup->block, 0.0);
	const gdouble gas = ENERGY / FLAME;
	const gdouble warmth = GAMMA * gas / (GAMMA - 1.0);
	/* the friction factor of a rough tube */
	const gdouble rough = 1.0 / lrg_det_square (13.2 + 4.0 * lrg_det_log10 (100.0 * spec->bore));
	const gdouble rubs = RUBS * spec->grip + MAX (setup->drag, 0.0);
	const gdouble port = setup->port > from ? setup->port - from : 0.0;
	const gdouble wall = setup->wall > 0.0 ? setup->wall : COLD;
	gdouble       x = 0.0, v = 0.0, t = 0.0, z = LIT, lost = 0.0, heat = 0.0, gone = 0.0;
	gdouble       p = 0.0, hot = FLAME, at_port = -1.0;

	memset (out, 0, sizeof *out);
	while (x < way && t < LONGEST)
	{
		const gdouble there = MAX (charge * z - gone, 1e-9);
		const gdouble room = spec->room + across * x - (charge * (1.0 - z)) / SOLID - COVOLUME * there;
		const gdouble energy = charge * z * ENERGY / (GAMMA - 1.0) - 0.5 * (mass * (1.0 + SPINS) + charge / 3.0) * v * v - lost;
		const gdouble holds = find_grip (spec, rubs, x);
		gdouble       a, taken;

		p = MAX (energy, 0.0) * (GAMMA - 1.0) / MAX (room, 1e-9);
		hot = MIN (MAX (energy, 0.0) * (GAMMA - 1.0) / (there * gas), FLAME);
		out->peak = MAX (out->peak, p);
		if (curve != NULL)
		{
			const LrgInteriorPoint now = { t, p, x, v };

			g_array_append_val (curve, now);
		}
		if (port > 0.0 && at_port < 0.0 && x >= port)
		{
			at_port = t;
			out->port = p;
		}
		/* the pressure at its base is lower than the mean, for the gas moves too */
		a = (p / (1.0 + charge / (3.0 * mass)) - holds) * across / (mass * (1.0 + SPINS));
		if (v <= 0.0 && a < 0.0)
			a = 0.0;
		/* what the gas that streams by gives to the wall, and still gas in the case */
		taken = WARMS * (rough * warmth * there / (spec->room + across * x) * 0.5 * v + 11.0) * (G_PI * spec->bore * x + 1.4 * spec->room / spec->bore) * MAX (hot - wall, 0.0) * STEP;
		heat += taken;
		lost += taken + holds * across * v * STEP;
		if (setup->gap > 0.0 && x > 0.0)
		{
			/* as fast as sound at the narrowest place, with the heat that it has */
			const gdouble leaks = MIN (0.65 * setup->gap * p / sqrt (gas * MAX (hot, wall)) * STEP, 0.5 * there);

			gone += leaks;
			lost += leaks * warmth * hot;
		}
		if (z < 1.0)
			z = MIN (z + burn->quick * lrg_det_pow (p * 1e-8, VIEILLE) * (1.0 + burn->grows * z) * lrg_det_pow (1.0 - z, ENDS) * STEP, 1.0);
		v = MAX (v + a * STEP, 0.0);
		x += v * STEP;
		t += STEP;
		/* it stands, and nothing more comes that could push it */
		if (v <= 0.0 && a <= 0.0 && (z >= 1.0 || t > 0.5 * LONGEST))
			break;
	}
	out->time = t;
	out->burnt = z;
	out->heat = heat;
	out->hot = hot;
	out->stuck = x < way;
	out->where = from + x;
	if (out->stuck)
		return;
	out->speed = v;
	out->muzzle = p;
	out->port_time = at_port >= 0.0 ? t - at_port : 0.0;
	/* The bullet, the gas that runs after it, and the thrust of what streams out of the open
	 * barrel as fast as sound until nothing is left: 0.9 of that at the first moment. */
	out->push = spec->bullet_mass * v + MAX (setup->block, 0.0) * v + (charge - gone) * (0.5 * v + 0.9 * (1.0 + 1.0 / GAMMA) * sqrt (2.0 / (GAMMA + 1.0)) * sqrt (GAMMA * gas * hot));
}

/* The quickness that gives the published pressure, for a way of burning, between @low and
 * @high. */
static gdouble
find_quickness (const LrgCartridgeSpec *spec,
                const LrgInteriorSetup *setup,
                gdouble                 grows,
                gdouble                 low,
                gdouble                 high,
                LrgInteriorShot        *out)
{
	Burn burn = { 0.0, grows };

	/* the pressure grows with it, over some orders of magnitude */
	while (high > 1.0005 * low)
	{
		burn.quick = sqrt (low * high);
		fire (spec, &burn, setup, out, NULL);
		if (out->peak < spec->pressure)
			low = burn.quick;
		else
			high = burn.quick;
	}
	return burn.quick;
}

/* Burning that gets faster holds the pressure up for longer, and so gives more speed for the
 * same highest pressure. */
static void
fit (LrgCartridge *self)
{
	LrgInteriorSetup setup;
	LrgInteriorShot  shot;
	gdouble          low = -0.7;
	gdouble          high = 8.0;
	gdouble          slowest = 5.0;
	gdouble          fastest = 50e3;
	guint            i;

	lrg_interior_setup_init (&setup, self->spec.barrel);
	for (i = 0; i < 9u; i++)
	{
		self->burn.grows = 0.5 * (low + high);
		self->burn.quick = find_quickness (&self->spec, &setup, self->burn.grows, slowest, fastest, &shot);
		/* the next way of burning is not far away: at most as much slower as it grows */
		slowest = self->burn.quick / (i == 0 ? 6.0 : 2.5);
		fastest = self->burn.quick * (i == 0 ? 6.0 : 2.5);
		if (shot.speed < self->spec.speed)
			low = self->burn.grows;
		else
			high = self->burn.grows;
	}
}

void
lrg_interior_fire (LrgCartridge           *cartridge,
                   const LrgInteriorSetup *setup,
                   LrgInteriorShot        *out)
{
	g_return_if_fail (LRG_IS_CARTRIDGE (cartridge));
	g_return_if_fail (setup != NULL && out != NULL);
	fire (&cartridge->spec, &cartridge->burn, setup, out, NULL);
}

GArray *
lrg_interior_get_curve (LrgCartridge           *cartridge,
                        const LrgInteriorSetup *setup,
                        guint                   most)
{
	g_autoptr(GArray) all = NULL;
	GArray           *some;
	LrgInteriorShot   shot;
	guint             i;

	g_return_val_if_fail (LRG_IS_CARTRIDGE (cartridge), NULL);
	g_return_val_if_fail (setup != NULL, NULL);

	all = g_array_new (FALSE, FALSE, sizeof (LrgInteriorPoint));
	fire (&cartridge->spec, &cartridge->burn, setup, &shot, all);
	some = g_array_new (FALSE, FALSE, sizeof (LrgInteriorPoint));
	most = MIN (MAX (most, 2u), all->len);
	for (i = 0; i < most; i++)
		g_array_append_val (some, g_array_index (all, LrgInteriorPoint, most > 1u ? (guint) ((guint64) i * (all->len - 1u) / (most - 1u)) : 0u));
	return some;
}

/* ==========================================================================
 * Making one
 * ========================================================================== */

LrgCartridge *
lrg_cartridge_new (const LrgCartridgeSpec  *spec,
                   GError                 **error)
{
	LrgCartridge *self;

	g_return_val_if_fail (spec != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!lrg_cartridge_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_CARTRIDGE, NULL);
	self->spec = *spec;
	fit (self);
	return self;
}

/* The speed that @spec has with its own bullet when all else is like @self. */
static gdouble
speed_by_weight (LrgCartridge           *self,
                 const LrgCartridgeSpec *spec)
{
	LrgInteriorSetup setup;
	LrgInteriorShot  shot;

	lrg_interior_setup_init (&setup, spec->barrel);
	(void) find_quickness (spec, &setup, self->burn.grows, 5.0, 50e3, &shot);
	return CLAMP (shot.speed, 30.0, 2000.0);
}

LrgCartridge *
lrg_cartridge_with_bullet (LrgCartridge  *self,
                           gdouble        grains,
                           gdouble        speed,
                           GError       **error)
{
	g_autoptr(LrgProjectile) bullet = NULL;
	LrgCartridge            *made;
	LrgCartridgeSpec         spec;
	const gdouble            old = LRG_IS_CARTRIDGE (self) ? self->spec.bullet_mass : 0.0;

	g_return_val_if_fail (LRG_IS_CARTRIDGE (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!isfinite (grains) || !isfinite (speed) || grains < 0.0 || speed < 0.0)
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC, "no bullet of %g grains flies at %g m/s", grains, speed);
		return NULL;
	}
	spec = self->spec;
	if (grains > 0.0)
	{
		const gdouble one = self->projectile != NULL ? lrg_projectile_get_grains (self->projectile) * LRG_GRAIN : spec.bullet_mass / spec.n_pellets;

		if (self->projectile != NULL)
		{
			bullet = lrg_projectile_with_grains (self->projectile, grains, error);
			if (bullet == NULL)
				return NULL;
		}
		/* a wad stays what it is */
		spec.bullet_mass += (grains * LRG_GRAIN - one) * spec.n_pellets;
	}
	else if (self->projectile != NULL)
		bullet = g_object_ref (self->projectile);
	if (!lrg_cartridge_spec_check (&spec, error))
		return NULL;
	if (speed > 0.0)
		spec.speed = speed;
	else if (fabs (spec.bullet_mass - old) > 1e-9)
		spec.speed = speed_by_weight (self, &spec);
	made = lrg_cartridge_new (&spec, error);
	if (made == NULL)
		return NULL;
	made->name = g_strdup (self->name);
	made->projectile = g_steal_pointer (&bullet);
	return made;
}

/* one key of a file into @spec */
static gboolean
read_key (LrgCartridgeSpec *spec,
          TerrainReader    *rd,
          const gchar      *key,
          const gchar      *path,
          YamlNode         *node)
{
	gfloat number;
	gint   value;
	guint  i;

	if (g_str_equal (key, "rim"))
	{
		if (!_lrg_terrain_rd_enum (rd, node, path, LRG_TYPE_CARTRIDGE_RIM, &value))
			return FALSE;
		spec->rim = (LrgCartridgeRim) value;
		return TRUE;
	}
	if (g_str_equal (key, "pellets"))
	{
		if (!_lrg_terrain_rd_number (rd, node, path, 1.0, 1000.0, &number))
			return FALSE;
		spec->n_pellets = (guint) number;
		return TRUE;
	}
	for (i = 0; i < G_N_ELEMENTS (numbers); i++)
	{
		if (!g_str_equal (key, numbers[i].name))
			continue;
		if (!_lrg_terrain_rd_number (rd, node, path, numbers[i].least, numbers[i].most, &number))
			return FALSE;
		G_STRUCT_MEMBER (gdouble, spec, numbers[i].offset) = (gdouble) number;
		return TRUE;
	}
	return _lrg_terrain_rd_fail (rd, path, "unknown key");
}

LrgCartridge *
lrg_cartridge_new_from_data (const gchar  *data,
                             gssize        length,
                             const gchar  *source,
                             GError      **error)
{
	g_autoptr(YamlParser)   parser = yaml_parser_new ();
	g_autoptr(GError)       wrong = NULL;
	g_autoptr(LrgCartridge)  self = NULL;
	g_autoptr(LrgProjectile) projectile = NULL;
	const gchar            *name = NULL;
	LrgCartridgeSpec        spec;
	TerrainReader           rd;
	YamlMapping            *map;
	gint                    kind = LRG_CARTRIDGE_KIND_9X19;
	gdouble                 usual;
	gfloat                  grains = 0.0f;
	guint                   i;

	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	rd.source = source != NULL ? source : "<data>";
	rd.domain = LRG_FIREARM_ERROR;
	rd.code = LRG_FIREARM_ERROR_FILE;
	rd.error = error;
	if (!yaml_parser_load_from_data (parser, data, length, &wrong))
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE, "%s: %s", rd.source, wrong->message);
		return NULL;
	}
	if (!_lrg_terrain_rd_mapping (&rd, yaml_parser_get_root (parser), "", &map))
		return NULL;
	/* what it is like comes first, wherever it stands */
	if (yaml_mapping_has_member (map, "like"))
	{
		g_autoptr(GEnumClass) kinds = g_type_class_ref (LRG_TYPE_CARTRIDGE_KIND);
		g_autofree gchar     *nick = NULL;
		const gchar          *like;
		const GEnumValue     *known;

		if (!_lrg_terrain_rd_string (&rd, yaml_mapping_get_member (map, "like"), "/like", &like))
			return NULL;
		/* names in GObject have no dots, those of cartridges do */
		nick = g_strdelimit (g_strdup (like), ".", '-');
		known = g_enum_get_value_by_nick (kinds, nick);
		if (known == NULL)
		{
			(void) _lrg_terrain_rd_fail (&rd, "/like", "there is no such cartridge");
			return NULL;
		}
		kind = known->value;
	}
	lrg_cartridge_spec_init (&spec, (LrgCartridgeKind) kind);
	/* what one bullet weighs is what all do, once it is known how many there are */
	if (yaml_mapping_has_member (map, "pellets") && !read_key (&spec, &rd, "pellets", "/pellets", yaml_mapping_get_member (map, "pellets")))
		return NULL;
	usual = spec.bullet_mass;
	if (yaml_mapping_has_member (map, "bullet-grains"))
	{
		if (yaml_mapping_has_member (map, "bullet-mass"))
		{
			(void) _lrg_terrain_rd_fail (&rd, "/bullet-grains", "its weight is said twice");
			return NULL;
		}
		if (!_lrg_terrain_rd_number (&rd, yaml_mapping_get_member (map, "bullet-grains"), "/bullet-grains", 1.6f, 15432.0f, &grains))
			return NULL;
		spec.bullet_mass = (gdouble) grains * LRG_GRAIN;
	}
	/* it weighs what the projectile does, unless the file says more */
	if (yaml_mapping_has_member (map, "projectile"))
	{
		g_autofree gchar *folder = source != NULL ? g_path_get_dirname (source) : NULL;
		g_autofree gchar *path = NULL;
		const gchar      *text;
		LrgTrajectoryBody body;

		if (!_lrg_terrain_rd_string (&rd, yaml_mapping_get_member (map, "projectile"), "/projectile", &text))
			return NULL;
		if (g_str_has_suffix (text, ".yaml") && folder != NULL && !g_path_is_absolute (text))
			path = g_build_filename (folder, text, NULL);
		projectile = lrg_projectile_find (path != NULL ? path : text, &wrong);
		if (projectile == NULL)
		{
			g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE, "%s: /projectile: %s", rd.source, wrong->message);
			return NULL;
		}
		if (grains > 0.0f)
		{
			LrgProjectile *other = lrg_projectile_with_grains (projectile, (gdouble) grains, &wrong);

			if (other == NULL)
			{
				g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE, "%s: /bullet-grains: %s", rd.source, wrong->message);
				return NULL;
			}
			g_object_unref (projectile);
			projectile = other;
		}
		lrg_projectile_get_body (projectile, &body);
		spec.bullet_mass = body.mass * spec.n_pellets;
	}
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *node = yaml_mapping_get_value (map, i);
		g_autofree gchar *path = g_strconcat ("/", key, NULL);

		if (g_str_equal (key, "like") || g_str_equal (key, "projectile") || g_str_equal (key, "bullet-grains"))
			continue;
		if (g_str_equal (key, "name"))
		{
			if (!_lrg_terrain_rd_string (&rd, node, path, &name))
				return NULL;
		}
		else if (!read_key (&spec, &rd, key, path, node))
			return NULL;
	}
	/* another weight and nothing about its speed: that follows */
	if (!yaml_mapping_has_member (map, "speed") && fabs (spec.bullet_mass - usual) > 0.005 * usual && lrg_cartridge_spec_check (&spec, NULL))
	{
		g_autoptr(LrgCartridge) as_usual = NULL;
		LrgCartridgeSpec        before = spec;

		before.bullet_mass = usual;
		as_usual = lrg_cartridge_new (&before, NULL);
		if (as_usual != NULL)
			spec.speed = speed_by_weight (as_usual, &spec);
	}
	self = lrg_cartridge_new (&spec, &wrong);
	if (self == NULL)
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE, "%s: %s", rd.source, wrong->message);
		return NULL;
	}
	self->name = g_strdup (name);
	self->projectile = g_steal_pointer (&projectile);
	return g_steal_pointer (&self);
}

/* "45-acp" is one that the engine knows, "my-load" one of a folder, "a/b.cartridge.yaml" a
 * file beside @source */
LrgCartridge *
_lrg_cartridge_find_beside (const gchar  *name,
                            const gchar  *source,
                            GError      **error)
{
	g_autoptr(GEnumClass) kinds = g_type_class_ref (LRG_TYPE_CARTRIDGE_KIND);
	g_autofree gchar     *nick = g_strdelimit (g_strdup (name), ".", '-');
	const GEnumValue     *kind = g_enum_get_value_by_nick (kinds, nick);
	g_autofree gchar     *path = NULL;

	if (kind != NULL)
	{
		LrgCartridgeSpec spec;

		lrg_cartridge_spec_init (&spec, (LrgCartridgeKind) kind->value);
		return lrg_cartridge_new (&spec, error);
	}
	if (g_str_has_suffix (name, ".yaml"))
	{
		g_autofree gchar *folder = source != NULL ? g_path_get_dirname (source) : NULL;

		path = folder != NULL && !g_path_is_absolute (name) ? g_build_filename (folder, name, NULL) : g_strdup (name);
	}
	else
		path = _lrg_data_find ("LRG_CARTRIDGE_PATH", "cartridges", name, ".cartridge.yaml");
	if (path == NULL)
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE, "there is no cartridge \"%s\"", name);
		return NULL;
	}
	return lrg_cartridge_new_from_file (path, error);
}

LrgCartridge *
lrg_cartridge_find (const gchar  *name,
                    GError      **error)
{
	g_return_val_if_fail (name != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	return _lrg_cartridge_find_beside (name, NULL, error);
}

gchar **
lrg_cartridge_list (void)
{
	return _lrg_data_list ("LRG_CARTRIDGE_PATH", "cartridges", ".cartridge.yaml");
}

LrgProjectile *
lrg_cartridge_get_projectile (LrgCartridge *self)
{
	g_return_val_if_fail (LRG_IS_CARTRIDGE (self), NULL);
	return self->projectile;
}

LrgCartridge *
lrg_cartridge_new_from_file (const gchar  *path,
                             GError      **error)
{
	g_autofree gchar *data = NULL;
	gsize             length;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &data, &length, error))
		return NULL;
	return lrg_cartridge_new_from_data (data, (gssize) length, path, error);
}

const gchar *
lrg_cartridge_get_name (LrgCartridge *self)
{
	g_return_val_if_fail (LRG_IS_CARTRIDGE (self), NULL);
	return self->name;
}

void
lrg_cartridge_get_spec (LrgCartridge     *self,
                        LrgCartridgeSpec *out)
{
	g_return_if_fail (LRG_IS_CARTRIDGE (self));
	g_return_if_fail (out != NULL);
	*out = self->spec;
}

static void
lrg_cartridge_finalize (GObject *object)
{
	LrgCartridge *self = LRG_CARTRIDGE (object);

	g_free (self->name);
	g_clear_object (&self->projectile);
	G_OBJECT_CLASS (lrg_cartridge_parent_class)->finalize (object);
}

static void
lrg_cartridge_class_init (LrgCartridgeClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_cartridge_finalize;
}

static void
lrg_cartridge_init (LrgCartridge *self)
{
	(void) self;
}
