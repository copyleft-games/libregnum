/* lrg-wiring.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every part has an inlet and most have an outlet, each of three nodes: live, neutral
 * and earth.  What feeds what is said by names; three contacts join the two then.
 */

#include <string.h>
#include <yaml-glib.h>
#include "../core/lrg-detmath-private.h"
#include "../lrg-log.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../substance/lrg-substance-library.h"
#include "../substance/lrg-substance-private.h"
#include "../substance/lrg-substance-property.h"
#include "lrg-circuit-private.h"
#include "lrg-wiring-private.h"

#define CONTACT       1e-3        /* ohm between two parts: a good one has 20 mV at 16 A or less */
#define ROOM          293.15
#define STALE         0.004       /* share by which a cable's ohms change until the circuit is told */
#define SIGMA         5.670374e-8
#define OXIDE         0.7         /* emissivity of oxidised copper: 0.65 to 0.78 by the tables */
#define STATE_VERSION 2u          /* 2: control logic */

/* What goes wrong.  A year has 8766 hours. */
#define LIFE          (20.0 * 8766.0 * 3600.0) /* s that insulation lasts at its working temperature, */
#define LIFE_HALVES   8.0         /* and K by which it lasts half as long: commentary on IEC 943 */
#define SHORT_LIFE    500.0       /* s at the most that is allowed in a short: a guess, by which the */
#define SHORT_HALVES  3.0         /* 5 s of the standard cost a hundredth; and K for half of that */
#define FAULT         0.1         /* ohm of the arc between two bare conductors: a guess */
#define BURNS_FOR     60.0        /* s until insulation that burns is gone: a guess */
#define ARC_VOLTS     20.0        /* across contacts that part, for */
#define ARC_SECONDS   0.01        /* a half wave of the mains */
#define ARC_LEAST     10.0        /* V below which nothing jumps */
#define MOST_KELVIN   6000.0
#define CLOSEST       1e-3        /* share of a cable nearest to its end at which it can break */
#define MAX_PARTS     65535u

enum { LIVE, NEUTRAL, EARTH, N_CORES };
enum { IN, OUT, N_PORTS };

typedef struct
{
	guint         serial;
	gchar        *name;               /* NULL: no part has this place */
	LrgWiringPart is;                 /* its texts are owned */
	guint         port[N_PORTS][N_CORES];
	guint         main;               /* what it is in the circuit */
	guint         core[N_CORES];      /* conductors that go through */
	guint         bond[2];            /* neutral to earth, earth to the ground */
	guint         contact[N_PORTS][N_CORES];
	guint         joined[N_PORTS];    /* number of what it is joined with, */
	guint         at[N_PORTS];        /* and at which side of that */
	gdouble       ambient;            /* K, 0: as everywhere */
	gdouble       kelvin[2];          /* conductors, insulation */
	gdouble       told;               /* K at which the circuit knows its ohms */
	/* follow from what it is */
	LrgSubstance *metal;
	gdouble       capacity[2];        /* J/(m K) of all loaded conductors */
	gdouble       through;            /* W/(m K) from them into the insulation */
	gdouble       off;                /* and to what is around */
	gdouble       shines;             /* W/(m K^4) */
	gdouble       lasts[2];           /* K at which its insulation can work, and in a short */
	gdouble       melts;              /* K of its metal */
	gdouble       lights;             /* K of its insulation, 0: it does not burn */
	gdouble       fuel;               /* J/m */
	/* what has happened to it */
	guint         harm;               /* LrgWiringHarm */
	gdouble       where;              /* share of its length from its inlet */
	gdouble       worn;               /* 0 to 1 of its insulation */
	gdouble       burnt;
	gdouble       start;              /* K when it was new, from where its heat is counted */
	gdouble       spark;              /* J that have jumped since the last step */
	gdouble       fault_watts;
	gdouble       burn_watts;
	guint         end[N_PORTS][N_CORES];  /* nodes at the broken place: towards inlet and outlet */
	guint         far[N_CORES];       /* the conductors behind it; core[] is before it */
	guint         across[N_CORES];    /* where it is not parted */
	guint         fault[2];           /* live to neutral, live to earth */
	/* what was found last, and for what: only spares doing it again */
	gdouble       ohms_at[2];         /* K; 0: nothing yet */
	gdouble       ohms_are[2];        /* by the metre at that */
	guint         ohms_of;            /* and at this number of changes to materials */
	gconstpointer signal;             /* the block of is.control, */
	gboolean      signal_not;
	guint64       signal_of;          /* as long as this is the number of the net's changes */
} Item;

typedef struct
{
	guint   id;
	guint   harm;                     /* 0: a spark */
	gdouble joules;
} Event;

struct _LrgWiring
{
	GObject     parent_instance;

	LrgCircuit *circuit;
	GPtrArray  *items;                /* Item; 0 is none */
	GHashTable *names;                /* gchar * of an item -> its place */
	guint       lowest;
	gboolean    loose;                /* ends may find what they are to be joined with */
	gdouble     ambient;
	LrgWiringHeat heat;               /* held is not kept, but reckoned */
	GArray     *events;               /* Event, only within a step */
	LrgControlNet *controls;
	gboolean    told;                 /* a guest: the host says what happens, */
	gboolean    telling;              /* and does so just now */
	guint64     changes;              /* another number once a part came, went or was joined anew */
};

enum
{
	SIGNAL_OPENED,
	SIGNAL_HARMED,
	SIGNAL_SPARK,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void lrg_wiring_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgWiring, lrg_wiring, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_wiring_stateful_init))

G_DEFINE_QUARK (lrg-wiring-error-quark, lrg_wiring_error)

#define ITEM(self, i) ((Item *) g_ptr_array_index ((self)->items, i))
#define SLOT(id)      ((id) & 0xffffu)
#define ID(serial, i) ((serial) << 16 | (i))

GType
lrg_wiring_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_WIRING_KIND_JUNCTION, "LRG_WIRING_KIND_JUNCTION", "junction" },
			{ LRG_WIRING_KIND_SOURCE, "LRG_WIRING_KIND_SOURCE", "source" },
			{ LRG_WIRING_KIND_BATTERY, "LRG_WIRING_KIND_BATTERY", "battery" },
			{ LRG_WIRING_KIND_SWITCH, "LRG_WIRING_KIND_SWITCH", "switch" },
			{ LRG_WIRING_KIND_FUSE, "LRG_WIRING_KIND_FUSE", "fuse" },
			{ LRG_WIRING_KIND_BREAKER, "LRG_WIRING_KIND_BREAKER", "breaker" },
			{ LRG_WIRING_KIND_RESIDUAL, "LRG_WIRING_KIND_RESIDUAL", "residual" },
			{ LRG_WIRING_KIND_TRANSFORMER, "LRG_WIRING_KIND_TRANSFORMER", "transformer" },
			{ LRG_WIRING_KIND_RECTIFIER, "LRG_WIRING_KIND_RECTIFIER", "rectifier" },
			{ LRG_WIRING_KIND_LAMP, "LRG_WIRING_KIND_LAMP", "lamp" },
			{ LRG_WIRING_KIND_LOAD, "LRG_WIRING_KIND_LOAD", "load" },
			{ LRG_WIRING_KIND_HEATER, "LRG_WIRING_KIND_HEATER", "heater" },
			{ LRG_WIRING_KIND_CABLE, "LRG_WIRING_KIND_CABLE", "cable" },
			{ LRG_WIRING_KIND_MOTOR, "LRG_WIRING_KIND_MOTOR", "motor" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgWiringKind", values));
	}
	return type;
}

/* ==========================================================================
 * What a part is
 * ========================================================================== */

/* What feeds nothing has one side only. */
GType
lrg_wiring_harm_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GFlagsValue values[] = {
			{ LRG_WIRING_HARM_CUT, "LRG_WIRING_HARM_CUT", "cut" },
			{ LRG_WIRING_HARM_SHORT, "LRG_WIRING_HARM_SHORT", "short" },
			{ LRG_WIRING_HARM_BURNT, "LRG_WIRING_HARM_BURNT", "burnt" },
			{ 0, NULL, NULL },
		};

		g_once_init_leave (&type, g_flags_register_static (g_intern_static_string ("LrgWiringHarm"), values));
	}
	return type;
}

static guint
count_ports (LrgWiringKind kind)
{
	return kind == LRG_WIRING_KIND_JUNCTION || kind == LRG_WIRING_KIND_SOURCE || kind == LRG_WIRING_KIND_BATTERY || kind == LRG_WIRING_KIND_LAMP ||
	       kind == LRG_WIRING_KIND_LOAD || kind == LRG_WIRING_KIND_HEATER || kind == LRG_WIRING_KIND_MOTOR ? 1 : 2;
}

void
lrg_wiring_part_init (LrgWiringPart *part,
                      LrgWiringKind  kind)
{
	g_return_if_fail (part != NULL);

	memset (part, 0, sizeof *part);
	part->kind = kind;
	part->volts = kind == LRG_WIRING_KIND_MOTOR ? 0.0 : kind == LRG_WIRING_KIND_BATTERY ? 12.0 : kind == LRG_WIRING_KIND_RECTIFIER ? 1.4 : 230.0;
	part->ohms = kind == LRG_WIRING_KIND_SOURCE ? 0.25 : kind == LRG_WIRING_KIND_BATTERY ? 0.02 : kind == LRG_WIRING_KIND_TRANSFORMER ? 0.1 : kind == LRG_WIRING_KIND_MOTOR ? 1.0 : 0.002;
	part->hertz = kind == LRG_WIRING_KIND_MOTOR ? 0.0 : 50.0;
	part->amps = kind == LRG_WIRING_KIND_RESIDUAL ? 0.03 : 16.0;
	part->curve = kind == LRG_WIRING_KIND_BREAKER ? LRG_CIRCUIT_CURVE_B : LRG_CIRCUIT_CURVE_GG;
	part->watts = kind == LRG_WIRING_KIND_LAMP ? 60.0 : kind == LRG_WIRING_KIND_HEATER ? 1000.0 : kind == LRG_WIRING_KIND_TRANSFORMER ? 2.0 : 100.0;
	part->power_factor = 1.0;
	part->ratio = 12.0 / 230.0;
	part->watt_hours = 500.0;
	part->level = 1.0;
	part->length = 10.0;
	part->area = 1.5;
	part->cores = 3;
	part->conductor = "copper";
	part->insulation = "pvc";
	part->cooling = 1.0;
	part->earthed = kind == LRG_WIRING_KIND_SOURCE;
	part->earth_ohms = 10.0;
}

/* The numbers of a part by their names in files.  NULL ends the list. */
typedef enum { DOUBLE, UINT, BOOL, TEXT, CURVE } FieldType;

typedef struct
{
	const gchar *key;
	gsize        offset;
	FieldType    type;
	guint        kinds;       /* a bit for each LrgWiringKind that looks at it */
} Field;

#define K(kind)  (1u << LRG_WIRING_KIND_##kind)
#define ALL      0xffffffffu
#define AT(name) G_STRUCT_OFFSET (LrgWiringPart, name)
/* what control logic may switch: not what protects, for that is to stay open */
#define SWITCHED (ALL & ~(K (JUNCTION) | K (CABLE) | K (FUSE) | K (BREAKER) | K (RESIDUAL)))

static const Field fields[] = {
	{ "from", AT (from), TEXT, ALL },
	{ "to", AT (to), TEXT, ALL },
	{ "volts", AT (volts), DOUBLE, K (SOURCE) | K (MOTOR) | K (BATTERY) | K (TRANSFORMER) | K (RECTIFIER) | K (LAMP) | K (LOAD) | K (HEATER) },
	{ "ohms", AT (ohms), DOUBLE, ALL & ~(K (JUNCTION) | K (LAMP) | K (LOAD) | K (HEATER) | K (CABLE)) },
	{ "hertz", AT (hertz), DOUBLE, K (SOURCE) | K (MOTOR) },
	{ "amps", AT (amps), DOUBLE, K (FUSE) | K (BREAKER) | K (RESIDUAL) },
	{ "curve", AT (curve), CURVE, K (FUSE) | K (BREAKER) },
	{ "watts", AT (watts), DOUBLE, K (TRANSFORMER) | K (LAMP) | K (LOAD) | K (HEATER) },
	{ "power-factor", AT (power_factor), DOUBLE, K (LOAD) },
	{ "ratio", AT (ratio), DOUBLE, K (TRANSFORMER) },
	{ "watt-hours", AT (watt_hours), DOUBLE, K (BATTERY) },
	{ "level", AT (level), DOUBLE, K (BATTERY) },
	{ "length", AT (length), DOUBLE, K (CABLE) },
	{ "area", AT (area), DOUBLE, K (CABLE) },
	{ "cores", AT (cores), UINT, K (CABLE) },
	{ "conductor", AT (conductor), TEXT, K (CABLE) },
	{ "insulation", AT (insulation), TEXT, K (CABLE) },
	{ "cooling", AT (cooling), DOUBLE, K (CABLE) },
	{ "earthed", AT (earthed), BOOL, ALL },
	{ "earth-ohms", AT (earth_ohms), DOUBLE, ALL },
	{ "open", AT (open), BOOL, ALL & ~K (JUNCTION) },
	{ "control", AT (control), TEXT, SWITCHED }
};

#undef AT

static gboolean
is_from (gdouble value,
         gdouble least,
         gdouble most)
{
	return value >= least && value <= most;
}

/* ----- Cables ----- */

/* How a cable gives off its heat.  IEC 60364-5-52 says what copper in PVC may carry
 * on a wall in air of 30 C until it has 70: I = 15.1 A S^0.625 for S in mm2 meets its
 * table to 2 % up to 16 mm2.  With the ohms of copper at 70 C, two loaded conductors
 * and 40 K that is, for each of them, */
#define GIVES 0.1176        /* W/(m K) for 1 mm2, and by the fourth root of the area */

static gdouble
ohms_by_metre (LrgSubstance *metal,
               gdouble       area,
               gdouble       kelvin)
{
	return lrg_substance_get_at (metal, lrg_substance_property_find ("resistivity"), kelvin, NAN, NAN) * 1e6 / area;
}

static gdouble
usual (gdouble value,
       gdouble otherwise)
{
	return isfinite (value) && value > 0.0 ? value : otherwise;
}

/* Fills in what follows from the metal, the insulation and the size. */
static gboolean
know_cable (Item    *item,
            GError **error)
{
	LrgSubstanceLibrary    *library = lrg_substance_library_get_default ();
	const LrgWiringPart    *is = &item->is;
	const guint             loaded = MIN (is->cores, 2);
	const gdouble           each = GIVES * sqrt (sqrt (is->area));
	const gdouble           across = sqrt (is->area * 4.0 / G_PI);      /* mm */
	g_autoptr(GError)       local = NULL;
	LrgSubstance           *metal;
	LrgSubstance           *around = NULL;
	gdouble                 thick = 0.0;
	gdouble                 into = 0.0;

	metal = lrg_substance_library_get (library, is->conductor != NULL && *is->conductor != '\0' ? is->conductor : "copper", &local);
	if (metal == NULL)
	{
		g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_SUBSTANCE, "The conductor: %s", local->message);
		return FALSE;
	}
	if (!is_from (lrg_substance_get (metal, lrg_substance_property_find ("resistivity")), 1e-10, 1.0))
	{
		g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_SUBSTANCE, "%s does not conduct", lrg_substance_get_name (metal));
		return FALSE;
	}
	if (is->insulation != NULL && *is->insulation != '\0')
	{
		around = lrg_substance_library_get (library, is->insulation, &local);
		if (around == NULL)
		{
			g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_SUBSTANCE, "The insulation: %s", local->message);
			return FALSE;
		}
		/* 0.7 mm round 1.5 mm2, 1 round 16, 1.4 round 50: near to IEC 60227 */
		thick = 0.6 + 0.11 * sqrt (is->area);
	}
	item->melts = usual (lrg_substance_get (metal, lrg_substance_property_find ("melting-point")), 1300.0);
	item->lights = 0.0;
	item->fuel = 0.0;
	if (around != NULL)
	{
		/* what is not made for wires: a little less than where it softens or burns */
		const gdouble soft = usual (lrg_substance_get (around, lrg_substance_property_find ("softening-point")), 433.15);
		const gdouble fire = lrg_substance_get (around, lrg_substance_property_find ("ignition-point"));

		item->lasts[1] = usual (lrg_substance_get (around, lrg_substance_property_find ("short-circuit-temperature")), MIN (soft, usual (fire, soft)));
		item->lasts[0] = usual (lrg_substance_get (around, lrg_substance_property_find ("working-temperature")), item->lasts[1] - 60.0);
		item->lights = usual (fire, 0.0);
		item->fuel = is->cores * G_PI * (across + thick) * thick * 1e-6 *
		             usual (lrg_substance_get (around, lrg_substance_property_find ("density")), 1400.0) *
		             usual (lrg_substance_get (around, lrg_substance_property_find ("burning-heat")), 0.0) *
		             (1.0 - CLAMP (lrg_substance_get (around, lrg_substance_property_find ("char-share")), 0.0, 1.0));
	}
	item->capacity[0] = loaded * is->area * 1e-6 * usual (lrg_substance_get (metal, lrg_substance_property_find ("density")), 8000.0) *
	                    usual (lrg_substance_get (metal, lrg_substance_property_find ("heat-capacity")), 400.0);
	item->capacity[1] = 0.0;
	if (around != NULL)
	{
		item->capacity[1] = loaded * G_PI * (across + thick) * thick * 1e-6 *
		                    usual (lrg_substance_get (around, lrg_substance_property_find ("density")), 1400.0) *
		                    usual (lrg_substance_get (around, lrg_substance_property_find ("heat-capacity")), 1000.0);
		into = lrg_det_log ((across + 2.0 * thick) / across) /
		       (2.0 * G_PI * usual (lrg_substance_get (around, lrg_substance_property_find ("conductivity")), 0.2));
	}
	item->through = into > 0.0 ? loaded / into : 0.0;
	/* what the insulation holds back is in the number of the standard */
	item->off = loaded * usual (is->cooling, 1.0) / MAX (1.0 / each - into, 0.1 / each);
	/* a bare wire that has been hot is black with oxide */
	item->shines = loaded * (around != NULL ? usual (lrg_substance_get (around, lrg_substance_property_find ("emissivity")), 0.9) : OXIDE) * SIGMA * G_PI *
	               (across + 2.0 * thick) * 1e-3;
	g_set_object (&item->metal, metal);
	return TRUE;
}

/* W/(m K) from what is @hot to what is around it: the more the hotter it glows.  Up to
 * 343 K that is in the number of the standard. */
static gdouble
gives_off (const Item *item,
           gdouble     hot,
           gdouble     ambient)
{
	const gdouble a = MAX (hot, 343.15);

	return item->off + item->shines * ((a * a + ambient * ambient) * (a + ambient) - (343.15 * 343.15 + ambient * ambient) * (343.15 + ambient));
}

gdouble
lrg_wiring_get_ampacity (const LrgWiringPart *part,
                         gdouble              ambient,
                         gdouble              kelvin)
{
	Item    item;
	gdouble hot = kelvin;
	gdouble watts = 0.0;
	guint   i;

	g_return_val_if_fail (part != NULL, NAN);

	memset (&item, 0, sizeof item);
	item.is = *part;
	if (part->kind != LRG_WIRING_KIND_CABLE || !is_from (part->area, 1e-3, 1e5) || part->cores < 1 || !(ambient > 0.0) || !(kelvin > ambient) ||
	    !isfinite (kelvin) || !know_cable (&item, NULL))
		return NAN;
	/* its outside is a little cooler than the conductor */
	for (i = 0; i < 40; i++)
	{
		watts = gives_off (&item, hot, ambient) * (hot - ambient);
		if (item.through > 0.0)
			hot = 0.5 * (hot + MAX (kelvin - watts / item.through, ambient));
	}
	watts = sqrt (watts / (MIN (part->cores, 2) * ohms_by_metre (item.metal, part->area, kelvin)));
	g_clear_object (&item.metal);
	return watts;
}

/* ==========================================================================
 * Places
 * ========================================================================== */

static void
item_free (gpointer data)
{
	Item *item = data;

	g_free (item->name);
	g_free ((gchar *) item->is.from);
	g_free ((gchar *) item->is.to);
	g_free ((gchar *) item->is.conductor);
	g_free ((gchar *) item->is.insulation);
	g_free ((gchar *) item->is.control);
	g_clear_object (&item->metal);
	g_free (item);
}

static void
own_texts (LrgWiringPart *part)
{
	part->from = g_strdup (part->from);
	part->to = g_strdup (part->to);
	part->conductor = g_strdup (part->conductor);
	part->insulation = g_strdup (part->insulation);
	part->control = g_strdup (part->control);
}

static Item *
find_item (LrgWiring *self,
           guint      id)
{
	Item *item = SLOT (id) > 0 && SLOT (id) < self->items->len ? ITEM (self, SLOT (id)) : NULL;

	return item != NULL && item->name != NULL && ID (item->serial, SLOT (id)) == id ? item : NULL;
}

/* The part @name means, and which side of it: "lamp", "main.in".  Without that it is
 * @side, or the one there is. */
static guint
find_end (LrgWiring   *self,
          const gchar *name,
          guint        side,
          guint       *out_side)
{
	gpointer place = NULL;

	if (name == NULL || *name == '\0')
		return 0;
	if (!g_hash_table_lookup_extended (self->names, name, NULL, &place))
	{
		const gchar      *dot = strrchr (name, '.');
		g_autofree gchar *short_name = NULL;

		if (dot == NULL || (strcmp (dot, ".in") != 0 && strcmp (dot, ".out") != 0))
			return 0;
		short_name = g_strndup (name, (gsize) (dot - name));
		if (!g_hash_table_lookup_extended (self->names, short_name, NULL, &place))
			return 0;
		side = strcmp (dot, ".in") == 0 ? IN : OUT;
	}
	{
		const Item *item = ITEM (self, GPOINTER_TO_UINT (place));

		*out_side = count_ports (item->is.kind) == 1 ? IN : side;
		return ID (item->serial, GPOINTER_TO_UINT (place));
	}
}

/* Joins all ends with what they name, and loosens those whose other end is gone. */
static void
join_all (LrgWiring *self)
{
	guint i;
	guint end;
	guint k;

	for (i = 1; i < self->items->len && self->loose; i++)
	{
		Item *item = ITEM (self, i);

		if (item->name == NULL)
			continue;
		for (end = 0; end < N_PORTS; end++)
		{
			const guint mine = end == OUT && count_ports (item->is.kind) == 2 ? OUT : IN;
			guint       at = 0;
			guint       other = find_end (self, end == IN ? item->is.from : item->is.to, end == IN ? OUT : IN, &at);

			/* to itself there is nothing to join, or it would short what it opens */
			if (other == ID (item->serial, i))
				other = 0;
			if (item->joined[end] == other && (other == 0 || item->at[end] == at))
				continue;
			for (k = 0; k < N_CORES; k++)
			{
				if (item->contact[end][k] != 0)
					(void) lrg_circuit_remove (self->circuit, item->contact[end][k]);
				item->contact[end][k] = other == 0 ? 0 : lrg_circuit_add_resistor (self->circuit, find_item (self, other)->port[at][k], item->port[mine][k], CONTACT);
			}
			item->joined[end] = other;
			item->at[end] = at;
		}
	}
	self->loose = FALSE;
}

/* ==========================================================================
 * Making parts
 * ========================================================================== */

static guint
put_resistor (LrgWiring  *self,
              guint       a,
              guint       b,
              gdouble     ohms,
              GError    **error)
{
	const LrgCircuitPart part = { .a = a, .b = b, .ohms = ohms };

	return lrg_circuit_add (self->circuit, &part, error);
}

/* Takes away what a part is in the circuit. */
static void
unmake (LrgWiring *self,
        Item      *item)
{
	guint p;
	guint k;

	for (p = 0; p < N_PORTS; p++)
		for (k = 0; k < N_CORES; k++)
			if (item->port[p][k] != 0)
				(void) lrg_circuit_remove_node (self->circuit, item->port[p][k]);
}

/* ohms_by_metre() of a cable, which asks for two temperatures again and again. */
static gdouble
ohms_now (Item   *item,
          guint   which,
          gdouble kelvin)
{
	const guint now = _lrg_substance_get_changes ();

	/* the metal may have been made another one while the level runs */
	if (item->ohms_of != now)
	{
		item->ohms_at[0] = item->ohms_at[1] = 0.0;
		item->ohms_of = now;
	}
	if (item->ohms_at[which] != kelvin)
	{
		item->ohms_are[which] = ohms_by_metre (item->metal, item->is.area, kelvin);
		item->ohms_at[which] = kelvin;
	}
	return item->ohms_are[which];
}

/* Tells the circuit what the conductors of a cable have, by their temperature. */
static void
tell_ohms (LrgWiring *self,
           Item      *item)
{
	const gdouble ohms = item->is.length * ohms_by_metre (item->metal, item->is.area, item->told);
	guint         k;

	for (k = 0; k < N_CORES; k++)
	{
		if (item->core[k] != 0)
			(void) lrg_circuit_set_ohms (self->circuit, item->core[k], item->far[k] != 0 ? ohms * item->where : ohms);
		if (item->far[k] != 0)
			(void) lrg_circuit_set_ohms (self->circuit, item->far[k], ohms * (1.0 - item->where));
	}
}

/* Makes the broken place of a cable what its harm says.  FALSE when there is no room for
 * it, and then it is whole. */
static gboolean
make_break (LrgWiring *self,
            Item      *item)
{
	const guint       cores = MIN (item->is.cores, N_CORES);
	const gboolean    broken = (item->harm & (LRG_WIRING_HARM_CUT | LRG_WIRING_HARM_SHORT)) != 0;
	LrgCircuitReading now;
	gboolean          closed;
	gboolean          room = TRUE;
	guint             p;
	guint             k;

	closed = item->core[LIVE] == 0 || !lrg_circuit_read (self->circuit, item->core[LIVE], &now) || now.closed;
	/* its conductors are made anew, in one piece or in two */
	for (k = 0; k < N_CORES; k++)
	{
		if (item->core[k] != 0)
			(void) lrg_circuit_remove (self->circuit, item->core[k]);
		for (p = 0; p < N_PORTS; p++)
		{
			if (item->end[p][k] != 0)
				(void) lrg_circuit_remove_node (self->circuit, item->end[p][k]);
			item->end[p][k] = 0;
		}
		item->core[k] = item->far[k] = item->across[k] = 0;
	}
	item->fault[0] = item->fault[1] = 0;
	for (k = 0; k < cores && broken; k++)
	{
		item->end[IN][k] = lrg_circuit_add_node (self->circuit);
		item->end[OUT][k] = lrg_circuit_add_node (self->circuit);
		room = room && item->end[IN][k] != 0 && item->end[OUT][k] != 0;
	}
	for (k = 0; k < cores && broken && room; k++)
	{
		item->core[k] = put_resistor (self, item->port[IN][k], item->end[IN][k], 1.0, NULL);
		item->far[k] = put_resistor (self, item->end[OUT][k], item->port[OUT][k], 1.0, NULL);
		if ((item->harm & LRG_WIRING_HARM_CUT) == 0)
			item->across[k] = put_resistor (self, item->end[IN][k], item->end[OUT][k], CONTACT, NULL);
		room = item->core[k] != 0 && item->far[k] != 0 && (item->across[k] != 0 || (item->harm & LRG_WIRING_HARM_CUT) != 0);
	}
	/* ends that hang apart touch nothing of each other */
	if ((item->harm & (LRG_WIRING_HARM_CUT | LRG_WIRING_HARM_SHORT)) == LRG_WIRING_HARM_SHORT && room)
		for (k = NEUTRAL; k < cores && room; k++)
		{
			item->fault[k - 1] = put_resistor (self, item->end[IN][LIVE], item->end[IN][k], FAULT, NULL);
			room = item->fault[k - 1] != 0;
		}
	if (!room)
	{
		item->harm &= ~(guint) (LRG_WIRING_HARM_CUT | LRG_WIRING_HARM_SHORT);
		(void) make_break (self, item);
		return FALSE;
	}
	for (k = 0; k < cores && !broken; k++)
		item->core[k] = put_resistor (self, item->port[IN][k], item->port[OUT][k], 1.0, NULL);
	tell_ohms (self, item);
	if (!closed)
		(void) lrg_circuit_set_closed (self->circuit, item->core[LIVE], FALSE);
	return TRUE;
}

/* What jumps where contacts part that carried something. */
static void
strike (LrgWiring  *self,
        Item       *item,
        guint       part)
{
	LrgCircuitReading now;

	if (part != 0 && lrg_circuit_read (self->circuit, part, &now) && now.closed && fabs (now.amps) > 0.0 &&
	    fabs (lrg_circuit_get_volts (self->circuit, item->port[IN][LIVE], item->port[IN][NEUTRAL])) >= ARC_LEAST)
		item->spark += ARC_VOLTS * ARC_SECONDS * fabs (now.amps);
}

/* Makes the nodes and parts of @item in the circuit. */
static gboolean
make (LrgWiring  *self,
      Item       *item,
      GError    **error)
{
	const LrgWiringPart *is = &item->is;
	const guint          ports = count_ports (is->kind);
	const guint          after = ports - 1;
	const guint         *in = item->port[IN];
	const guint         *out = item->port[after];
	LrgCircuitPart       part = { 0 };
	gboolean             through = FALSE;
	guint                p;
	guint                k;

	for (p = 0; p < ports; p++)
		for (k = 0; k < N_CORES; k++)
		{
			item->port[p][k] = lrg_circuit_add_node (self->circuit);
			if (item->port[p][k] == 0)
			{
				g_set_error (error, LRG_CIRCUIT_ERROR, LRG_CIRCUIT_ERROR_FULL, "There are too many");
				return FALSE;
			}
		}
	part.a = in[LIVE];
	part.b = in[NEUTRAL];
	part.volts = is->volts;
	part.ohms = is->ohms;
	part.amps = is->amps;
	part.watts = is->watts;
	part.power_factor = is->power_factor;
	part.hertz = is->hertz;
	part.ratio = is->ratio;
	part.watt_hours = is->watt_hours;
	part.level = is->level;
	part.curve = is->curve;
	part.open = is->open;
	switch (is->kind)
	{
	case LRG_WIRING_KIND_SOURCE:
	case LRG_WIRING_KIND_MOTOR:
		part.kind = LRG_CIRCUIT_KIND_SOURCE;
		break;
	case LRG_WIRING_KIND_BATTERY:
		part.kind = LRG_CIRCUIT_KIND_BATTERY;
		break;
	case LRG_WIRING_KIND_LAMP:
		part.kind = LRG_CIRCUIT_KIND_LAMP;
		break;
	case LRG_WIRING_KIND_LOAD:
		part.kind = LRG_CIRCUIT_KIND_LOAD;
		break;
	case LRG_WIRING_KIND_HEATER:
		part.kind = LRG_CIRCUIT_KIND_RESISTOR;
		part.ohms = is->watts > 0.0 ? is->volts * is->volts / is->watts : INFINITY;
		break;
	case LRG_WIRING_KIND_SWITCH:
	case LRG_WIRING_KIND_FUSE:
	case LRG_WIRING_KIND_BREAKER:
	case LRG_WIRING_KIND_RECTIFIER:
		part.kind = is->kind == LRG_WIRING_KIND_SWITCH ? LRG_CIRCUIT_KIND_SWITCH :
		            is->kind == LRG_WIRING_KIND_FUSE ? LRG_CIRCUIT_KIND_FUSE :
		            is->kind == LRG_WIRING_KIND_BREAKER ? LRG_CIRCUIT_KIND_BREAKER : LRG_CIRCUIT_KIND_ONE_WAY;
		part.b = out[LIVE];
		through = TRUE;
		break;
	case LRG_WIRING_KIND_RESIDUAL:
	case LRG_WIRING_KIND_TRANSFORMER:
		part.kind = is->kind == LRG_WIRING_KIND_RESIDUAL ? LRG_CIRCUIT_KIND_RESIDUAL : LRG_CIRCUIT_KIND_TRANSFORMER;
		if (is->kind == LRG_WIRING_KIND_RESIDUAL)
		{
			part.b = out[LIVE];
			part.c = in[NEUTRAL];
		}
		else
			part.c = out[LIVE];
		part.d = out[NEUTRAL];
		break;
	case LRG_WIRING_KIND_CABLE:
		for (k = 0; k < MIN (is->cores, N_CORES); k++)
		{
			item->core[k] = put_resistor (self, in[k], out[k], is->length * ohms_by_metre (item->metal, is->area, item->told), error);
			if (item->core[k] == 0)
				return FALSE;
		}
		if (is->open)
			(void) lrg_circuit_set_closed (self->circuit, item->core[LIVE], FALSE);
		break;
	case LRG_WIRING_KIND_JUNCTION:
	default:
		break;
	}
	if (is->kind != LRG_WIRING_KIND_CABLE && is->kind != LRG_WIRING_KIND_JUNCTION)
	{
		item->main = lrg_circuit_add (self->circuit, &part, error);
		if (item->main == 0)
			return FALSE;
	}
	if (through)
		item->core[NEUTRAL] = put_resistor (self, in[NEUTRAL], out[NEUTRAL], CONTACT, NULL);
	if (ports == 2 && is->kind != LRG_WIRING_KIND_CABLE)
		item->core[EARTH] = put_resistor (self, in[EARTH], out[EARTH], CONTACT, NULL);
	if (is->earthed)
	{
		if (is->kind == LRG_WIRING_KIND_SOURCE || is->kind == LRG_WIRING_KIND_BATTERY || is->kind == LRG_WIRING_KIND_TRANSFORMER)
			item->bond[0] = put_resistor (self, out[NEUTRAL], out[EARTH], CONTACT, NULL);
		item->bond[1] = put_resistor (self, out[EARTH], LRG_CIRCUIT_EARTH, is->earth_ohms, error);
		if (item->bond[1] == 0)
			return FALSE;
	}
	return TRUE;
}

static gboolean
check (const LrgWiringPart  *part,
       GError              **error)
{
	const gchar *fault = NULL;

	if ((part->from != NULL && !g_utf8_validate (part->from, -1, NULL)) || (part->to != NULL && !g_utf8_validate (part->to, -1, NULL)) ||
	    (part->control != NULL && !g_utf8_validate (part->control, -1, NULL)) ||
	    (part->conductor != NULL && !g_utf8_validate (part->conductor, -1, NULL)) || (part->insulation != NULL && !g_utf8_validate (part->insulation, -1, NULL)))
		fault = "a name in it is no UTF-8";
	else if ((guint) part->kind > LRG_WIRING_KIND_MOTOR)
		fault = "there is no such kind of part";
	else if (part->control != NULL && *part->control != '\0' && (SWITCHED & 1u << part->kind) == 0)
		fault = "control logic does not switch this kind";
	else if (part->control != NULL && (strchr (part->control, ',') != NULL || strcmp (part->control, "!") == 0))
		fault = "one name controls it";
	else if (part->kind == LRG_WIRING_KIND_CABLE && !is_from (part->length, 1e-3, 1e7))
		fault = "a cable has from 1 mm to 10000 km";
	else if (part->kind == LRG_WIRING_KIND_CABLE && !is_from (part->area, 1e-3, 1e5))
		fault = "a conductor has from 0.001 to 100000 mm2";
	else if (part->kind == LRG_WIRING_KIND_CABLE && (part->cores < 1 || part->cores > N_CORES))
		fault = "a cable has 1 to 3 conductors";
	else if (part->kind == LRG_WIRING_KIND_CABLE && !is_from (part->cooling, 1e-3, 1e3))
		fault = "its cooling is not from 0.001 to 1000";
	else if (part->kind == LRG_WIRING_KIND_HEATER && (!is_from (part->watts, 0.0, 1e12) || !is_from (part->volts, 1e-6, 1e9)))
		fault = "a heater needs volts and watts";
	else if (part->earthed && !is_from (part->earth_ohms, 0.0, 1e12))
		fault = "the ohms of its electrode are no number, or less than 0";
	if (fault == NULL)
		return TRUE;
	g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_VALUE, "The part cannot be: %s", fault);
	return FALSE;
}

guint
lrg_wiring_add (LrgWiring            *self,
                const gchar          *name,
                const LrgWiringPart  *part,
                GError              **error)
{
	g_autoptr(GError) local = NULL;
	Item             *item;
	guint             slot;
	guint             serial;

	g_return_val_if_fail (LRG_IS_WIRING (self), 0);
	g_return_val_if_fail (part != NULL, 0);
	g_return_val_if_fail (error == NULL || *error == NULL, 0);

	if (name == NULL || *name == '\0' || !g_utf8_validate (name, -1, NULL))
	{
		g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_NAME, "A part needs a name");
		return 0;
	}
	if (g_hash_table_contains (self->names, name))
	{
		g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_NAME, "There is a \"%s\" already", name);
		return 0;
	}
	if (!check (part, error))
		return 0;
	for (slot = self->lowest; slot < self->items->len && ITEM (self, slot)->name != NULL; slot++)
		;
	if (slot > MAX_PARTS)
	{
		g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_FULL, "There are %u parts already", MAX_PARTS);
		return 0;
	}
	item = g_new0 (Item, 1);
	item->is = *part;
	own_texts (&item->is);
	item->kelvin[0] = item->kelvin[1] = item->told = item->start = self->ambient;
	if ((part->kind == LRG_WIRING_KIND_CABLE && !know_cable (item, error)) || !make (self, item, &local))
	{
		if (local != NULL)
			g_set_error (error, LRG_WIRING_ERROR, g_error_matches (local, LRG_CIRCUIT_ERROR, LRG_CIRCUIT_ERROR_FULL) ? LRG_WIRING_ERROR_FULL : LRG_WIRING_ERROR_VALUE,
			             "\"%s\": %s", name, local->message);
		unmake (self, item);
		item_free (item);
		return 0;
	}
	item->name = g_strdup (name);
	serial = slot < self->items->len ? ITEM (self, slot)->serial : 0;
	item->serial = serial;
	if (slot == self->items->len)
		g_ptr_array_add (self->items, item);
	else
	{
		item_free (ITEM (self, slot));
		g_ptr_array_index (self->items, slot) = item;
	}
	self->lowest = slot + 1;
	g_hash_table_insert (self->names, item->name, GUINT_TO_POINTER (slot));
	self->loose = TRUE;
	self->changes++;
	return ID (serial, slot);
}

/* J in a cable since it was new. */
static gdouble
holds (const Item *item)
{
	return item->metal == NULL ? 0.0 :
	       item->is.length * (item->capacity[0] * (item->kelvin[0] - item->start) + item->capacity[1] * (item->kelvin[1] - item->start));
}

gboolean
lrg_wiring_remove (LrgWiring *self,
                   guint      id)
{
	Item *item;
	Item *place;

	g_return_val_if_fail (LRG_IS_WIRING (self), FALSE);

	item = find_item (self, id);
	if (item == NULL)
		return FALSE;
	(void) g_hash_table_remove (self->names, item->name);
	/* what is in it goes with it */
	self->heat.given += holds (item);
	/* the contacts of others go with its nodes, and they find that out in join_all() */
	unmake (self, item);
	place = g_new0 (Item, 1);
	place->serial = (item->serial + 1) & 0xffffu;
	item_free (item);
	g_ptr_array_index (self->items, SLOT (id)) = place;
	self->lowest = MIN (self->lowest, SLOT (id));
	self->loose = TRUE;
	self->changes++;
	return TRUE;
}

/* ==========================================================================
 * Asking and changing
 * ========================================================================== */

LrgCircuit *
lrg_wiring_get_circuit (LrgWiring *self)
{
	g_return_val_if_fail (LRG_IS_WIRING (self), NULL);
	join_all (self);
	return self->circuit;
}

guint
lrg_wiring_find (LrgWiring   *self,
                 const gchar *name)
{
	gpointer place = NULL;

	g_return_val_if_fail (LRG_IS_WIRING (self), 0);

	if (name == NULL || !g_hash_table_lookup_extended (self->names, name, NULL, &place))
		return 0;
	return ID (ITEM (self, GPOINTER_TO_UINT (place))->serial, GPOINTER_TO_UINT (place));
}

const gchar *
lrg_wiring_get_name (LrgWiring *self,
                     guint      id)
{
	const Item *item;

	g_return_val_if_fail (LRG_IS_WIRING (self), NULL);
	item = find_item (self, id);
	return item != NULL ? item->name : NULL;
}

/* Whether only the host may change what happens to parts */
static gboolean
is_deaf (LrgWiring *self)
{
	return self->told && !self->telling;
}

/* Whether current could go through, and has not to be renewed. */
static void
look_at (LrgWiring         *self,
         const Item        *item,
         LrgCircuitReading *now)
{
	memset (now, 0, sizeof *now);
	now->closed = TRUE;
	if (item->main != 0)
		(void) lrg_circuit_read (self->circuit, item->main, now);
	else if (item->core[LIVE] != 0)
	{
		(void) lrg_circuit_read (self->circuit, item->core[LIVE], now);
		now->worn = item->worn;
		now->broken = item->harm != 0;
	}
}

gboolean
lrg_wiring_get (LrgWiring     *self,
                guint          id,
                LrgWiringPart *out)
{
	const Item       *item;
	LrgCircuitReading now;

	g_return_val_if_fail (LRG_IS_WIRING (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	item = find_item (self, id);
	if (item == NULL)
		return FALSE;
	join_all (self);
	look_at (self, item, &now);
	*out = item->is;
	out->open = !now.closed;
	if (item->is.kind == LRG_WIRING_KIND_BATTERY)
		out->level = now.level;
	return TRUE;
}

guint *
lrg_wiring_list (LrgWiring *self,
                 guint     *n_ids)
{
	g_autoptr(GArray) list = g_array_new (FALSE, FALSE, sizeof (guint));
	guint             i;

	g_return_val_if_fail (LRG_IS_WIRING (self), NULL);
	g_return_val_if_fail (n_ids != NULL, NULL);

	for (i = 1; i < self->items->len; i++)
	{
		const guint id = ID (ITEM (self, i)->serial, i);

		if (ITEM (self, i)->name != NULL)
			g_array_append_val (list, id);
	}
	*n_ids = list->len;
	return (guint *) (gpointer) g_array_free (g_steal_pointer (&list), FALSE);
}

gboolean
_lrg_wiring_join (LrgWiring   *self,
                  guint        id,
                  const gchar *from,
                  const gchar *to)
{
	Item  *item;
	gchar *texts[2];

	g_return_val_if_fail (LRG_IS_WIRING (self), FALSE);

	item = find_item (self, id);
	if (item == NULL || (from != NULL && !g_utf8_validate (from, -1, NULL)) || (to != NULL && !g_utf8_validate (to, -1, NULL)))
		return FALSE;
	if (g_strcmp0 (item->is.from, from) == 0 && g_strcmp0 (item->is.to, to) == 0)
		return TRUE;
	/* pulled out while it was in use */
	if (item->joined[IN] != 0 && g_strcmp0 (item->is.from, from) != 0)
		strike (self, item, item->contact[IN][LIVE]);
	/* they may be the ones it has */
	texts[0] = g_strdup (from);
	texts[1] = g_strdup (to);
	g_free ((gchar *) item->is.from);
	g_free ((gchar *) item->is.to);
	item->is.from = texts[0];
	item->is.to = texts[1];
	self->loose = TRUE;
	self->changes++;
	return TRUE;
}

gboolean
lrg_wiring_join (LrgWiring   *self,
                 guint        id,
                 const gchar *from,
                 const gchar *to)
{
	g_return_val_if_fail (LRG_IS_WIRING (self), FALSE);

	/* a guest does not plug anything in by itself */
	return !is_deaf (self) && _lrg_wiring_join (self, id, from, to);
}

gchar **
lrg_wiring_get_loose (LrgWiring *self)
{
	g_autoptr(GPtrArray) out = g_ptr_array_new_with_free_func (g_free);
	guint                i;
	guint                end;

	g_return_val_if_fail (LRG_IS_WIRING (self), NULL);

	join_all (self);
	for (i = 1; i < self->items->len; i++)
		for (end = 0; end < N_PORTS; end++)
		{
			const Item  *item = ITEM (self, i);
			const gchar *want = end == IN ? item->is.from : item->is.to;

			if (item->name != NULL && item->joined[end] == 0 && want != NULL && *want != '\0')
				g_ptr_array_add (out, g_strdup_printf ("%s: %s", item->name, want));
			if (end == OUT && item->name != NULL && item->is.control != NULL && *item->is.control != '\0' &&
			    !lrg_control_net_get (self->controls, item->is.control, NULL))
				g_ptr_array_add (out, g_strdup_printf ("%s: %s", item->name, item->is.control));
		}
	g_ptr_array_add (out, NULL);
	return (gchar **) g_ptr_array_free (g_steal_pointer (&out), FALSE);
}

gboolean
lrg_wiring_set_closed (LrgWiring *self,
                       guint      id,
                       gboolean   closed)
{
	Item *item;

	g_return_val_if_fail (LRG_IS_WIRING (self), FALSE);

	item = find_item (self, id);
	if (item == NULL || item->is.kind == LRG_WIRING_KIND_JUNCTION || is_deaf (self))
		return FALSE;
	/* breakers and fuses put out their arc inside */
	if (!closed && (item->is.kind == LRG_WIRING_KIND_SWITCH || item->is.kind == LRG_WIRING_KIND_CABLE))
		strike (self, item, item->main != 0 ? item->main : item->core[LIVE]);
	return lrg_circuit_set_closed (self->circuit, item->main != 0 ? item->main : item->core[LIVE], closed);
}

gboolean
lrg_wiring_harm (LrgWiring     *self,
                 guint          id,
                 LrgWiringHarm  harm,
                 gdouble        where)
{
	Item *item;

	g_return_val_if_fail (LRG_IS_WIRING (self), FALSE);

	item = find_item (self, id);
	if (item == NULL || is_deaf (self) || item->metal == NULL || harm == 0 || (harm & ~(LRG_WIRING_HARM_CUT | LRG_WIRING_HARM_SHORT)) != 0 || !is_from (where, 0.0, 1.0))
		return FALSE;
	if ((harm & ~item->harm) == 0)
		return TRUE;
	/* one that hangs in two pieces is not cut again */
	if ((item->harm & LRG_WIRING_HARM_CUT) == 0)
	{
		if ((harm & LRG_WIRING_HARM_CUT) != 0)
			strike (self, item, item->core[LIVE]);
		if ((item->harm & LRG_WIRING_HARM_SHORT) == 0)
			item->where = CLAMP (where, CLOSEST, 1.0 - CLOSEST);
	}
	item->harm |= harm;
	return make_break (self, item);
}

guint
lrg_wiring_get_end (LrgWiring *self,
                    guint      id,
                    gboolean   outlet,
                    guint      conductor)
{
	const Item *item;

	g_return_val_if_fail (LRG_IS_WIRING (self), 0);

	item = find_item (self, id);
	return item != NULL && conductor < N_CORES ? item->end[outlet ? OUT : IN][conductor] : 0;
}

void
lrg_wiring_get_heat (LrgWiring     *self,
                     LrgWiringHeat *out)
{
	guint i;

	g_return_if_fail (LRG_IS_WIRING (self));
	g_return_if_fail (out != NULL);

	*out = self->heat;
	for (i = 1; i < self->items->len; i++)
		if (ITEM (self, i)->name != NULL)
			out->held += holds (ITEM (self, i));
}

gboolean
lrg_wiring_set_volts (LrgWiring *self,
                      guint      id,
                      gdouble    volts)
{
	Item *item;

	g_return_val_if_fail (LRG_IS_WIRING (self), FALSE);

	item = find_item (self, id);
	if (item == NULL || (item->is.kind != LRG_WIRING_KIND_SOURCE && item->is.kind != LRG_WIRING_KIND_MOTOR) ||
	    !lrg_circuit_set_volts (self->circuit, item->main, volts))
		return FALSE;
	item->is.volts = volts;
	return TRUE;
}

gboolean
lrg_wiring_get_supply (LrgWiring *self,
                       guint      id,
                       gdouble   *volts,
                       gdouble   *ohms)
{
	const Item *item;

	g_return_val_if_fail (LRG_IS_WIRING (self), FALSE);
	g_return_val_if_fail (volts != NULL && ohms != NULL, FALSE);

	*volts = 0.0;
	*ohms = INFINITY;
	item = find_item (self, id);
	if (item == NULL || (item->is.kind != LRG_WIRING_KIND_SOURCE && item->is.kind != LRG_WIRING_KIND_MOTOR))
		return FALSE;
	join_all (self);
	return lrg_circuit_get_supply (self->circuit, item->main, volts, ohms);
}

gboolean
lrg_wiring_set_ohms (LrgWiring *self,
                     guint      id,
                     gdouble    ohms)
{
	Item *item;

	g_return_val_if_fail (LRG_IS_WIRING (self), FALSE);

	item = find_item (self, id);
	if (item == NULL || (item->is.kind != LRG_WIRING_KIND_SOURCE && item->is.kind != LRG_WIRING_KIND_MOTOR) || !is_from (ohms, 0.0, 1e12) ||
	    !lrg_circuit_set_ohms (self->circuit, item->main, ohms))
		return FALSE;
	item->is.ohms = ohms;
	return TRUE;
}

gboolean
lrg_wiring_set_watts (LrgWiring *self,
                      guint      id,
                      gdouble    watts)
{
	Item *item;

	g_return_val_if_fail (LRG_IS_WIRING (self), FALSE);

	item = find_item (self, id);
	if (item == NULL || !is_from (watts, 0.0, 1e12))
		return FALSE;
	if (item->is.kind == LRG_WIRING_KIND_LOAD ? !lrg_circuit_set_watts (self->circuit, item->main, watts) :
	    item->is.kind != LRG_WIRING_KIND_HEATER ||
	    !lrg_circuit_set_ohms (self->circuit, item->main, watts > 0.0 ? item->is.volts * item->is.volts / watts : INFINITY))
		return FALSE;
	item->is.watts = watts;
	return TRUE;
}

gboolean
lrg_wiring_set_control (LrgWiring   *self,
                        guint        id,
                        const gchar *control)
{
	Item *item;

	g_return_val_if_fail (LRG_IS_WIRING (self), FALSE);

	item = find_item (self, id);
	if (item == NULL)
		return FALSE;
	if (control != NULL && *control == '\0')
		control = NULL;
	if (control != NULL && ((SWITCHED & 1u << item->is.kind) == 0 || strchr (control, ',') != NULL || strcmp (control, "!") == 0 ||
	                        !g_utf8_validate (control, -1, NULL)))
		return FALSE;
	(void) g_set_str ((gchar **) &item->is.control, control);
	item->signal = NULL;
	item->signal_of = G_MAXUINT64;
	return TRUE;
}

gboolean
lrg_wiring_renew (LrgWiring *self,
                  guint      id)
{
	Item *item;

	g_return_val_if_fail (LRG_IS_WIRING (self), FALSE);

	item = find_item (self, id);
	if (is_deaf (self))
		return FALSE;
	if (item == NULL || item->metal == NULL)
		return item != NULL && item->main != 0 && lrg_circuit_renew (self->circuit, item->main);
	/* a new cable, as warm as what is around it */
	self->heat.given += holds (item);
	item->start = item->kelvin[0] = item->kelvin[1] = item->told = item->ambient > 0.0 ? item->ambient : self->ambient;
	item->harm = 0;
	item->where = item->worn = item->burnt = item->fault_watts = item->burn_watts = 0.0;
	return make_break (self, item);
}

gboolean
lrg_wiring_set_ambient (LrgWiring *self,
                        guint      id,
                        gdouble    kelvin)
{
	Item *item;

	g_return_val_if_fail (LRG_IS_WIRING (self), FALSE);

	if (!is_from (kelvin, 1.0, 5000.0))
		return FALSE;
	if (id == 0)
	{
		self->ambient = kelvin;
		return TRUE;
	}
	item = find_item (self, id);
	if (item == NULL || item->is.kind != LRG_WIRING_KIND_CABLE)
		return FALSE;
	item->ambient = kelvin;
	return TRUE;
}

guint
lrg_wiring_get_node (LrgWiring *self,
                     guint      id,
                     gboolean   outlet,
                     guint      conductor)
{
	const Item *item;

	g_return_val_if_fail (LRG_IS_WIRING (self), 0);

	item = find_item (self, id);
	if (item == NULL || conductor >= N_CORES)
		return 0;
	return item->port[outlet ? count_ports (item->is.kind) - 1 : IN][conductor];
}

guint64
_lrg_wiring_get_changes (LrgWiring *self)
{
	return self->changes;
}

gboolean
_lrg_wiring_read_load (LrgWiring *self,
                       guint      id,
                       gdouble   *volts,
                       gdouble   *watts,
                       gdouble   *kelvin)
{
	const Item       *item = find_item (self, id);
	LrgCircuitReading now;

	if (item == NULL)
		return FALSE;
	join_all (self);
	look_at (self, item, &now);
	*volts = lrg_circuit_get_volts (self->circuit, item->port[IN][LIVE], item->port[IN][NEUTRAL]);
	*watts = now.watts;
	*kelvin = now.kelvin;
	return TRUE;
}

gboolean
_lrg_wiring_get_harm (LrgWiring *self,
                      guint      id,
                      guint     *harm,
                      gdouble   *fire)
{
	const Item *item = find_item (self, id);

	if (item == NULL)
		return FALSE;
	/* as reading does: when things are joined and solved is part of what comes out */
	join_all (self);
	(void) lrg_circuit_solve (self->circuit);
	if (harm != NULL)
		*harm = item->harm;
	if (fire != NULL)
		*fire = item->burn_watts;
	return TRUE;
}

gboolean
lrg_wiring_read (LrgWiring        *self,
                 guint             id,
                 LrgWiringReading *reading)
{
	const Item       *item;
	LrgCircuitReading now;
	LrgCircuitReading core;
	const guint      *in;
	guint             i;
	guint             k;

	g_return_val_if_fail (LRG_IS_WIRING (self), FALSE);
	g_return_val_if_fail (reading != NULL, FALSE);

	memset (reading, 0, sizeof *reading);
	item = find_item (self, id);
	if (item == NULL)
		return FALSE;
	join_all (self);
	look_at (self, item, &now);
	in = item->port[IN];
	reading->volts = lrg_circuit_get_volts (self->circuit, in[LIVE], in[NEUTRAL]);
	reading->amps = now.amps;
	reading->watts = now.watts;
	reading->hertz = lrg_circuit_get_hertz (self->circuit, in[LIVE]);
	reading->casing = lrg_circuit_get_volts (self->circuit, in[EARTH], LRG_CIRCUIT_EARTH);
	reading->kelvin = now.kelvin;
	reading->worn = now.worn;
	reading->level = now.level;
	reading->closed = now.closed;
	reading->broken = now.broken;
	switch (item->is.kind)
	{
	case LRG_WIRING_KIND_SOURCE:
	case LRG_WIRING_KIND_BATTERY:
		reading->amps = 0.0 - now.amps;
		reading->watts = 0.0 - now.watts;
		break;
	case LRG_WIRING_KIND_LAMP:
	case LRG_WIRING_KIND_LOAD:
	case LRG_WIRING_KIND_HEATER:
		reading->share = item->is.watts > 0.0 ? now.watts / item->is.watts : 0.0;
		break;
	case LRG_WIRING_KIND_RESIDUAL:
		reading->astray = fabs (now.amps + now.second_amps);
		break;
	case LRG_WIRING_KIND_CABLE:
		reading->kelvin = item->kelvin[0];
		for (k = 0; k < N_CORES; k++)
		{
			if (k != LIVE && item->core[k] != 0 && lrg_circuit_read (self->circuit, item->core[k], &core))
				reading->watts += core.watts;
			if (item->far[k] != 0 && lrg_circuit_read (self->circuit, item->far[k], &core))
				reading->watts += core.watts;
		}
		reading->harm = (LrgWiringHarm) item->harm;
		reading->where = item->where;
		reading->arc = item->fault_watts;
		reading->fire = item->burn_watts;
		break;
	case LRG_WIRING_KIND_JUNCTION:
		/* what goes in comes out: half of what is in all contacts here */
		for (i = 1; i < self->items->len; i++)
			for (k = 0; k < N_PORTS; k++)
				if ((i == SLOT (id) || ITEM (self, i)->joined[k] == id) && ITEM (self, i)->contact[k][LIVE] != 0 &&
				    lrg_circuit_read (self->circuit, ITEM (self, i)->contact[k][LIVE], &core))
					reading->amps += 0.5 * fabs (core.amps);
		break;
	default:
		break;
	}
	return TRUE;
}

/* ==========================================================================
 * Control logic
 * ========================================================================== */

LrgControlNet *
lrg_wiring_get_controls (LrgWiring *self)
{
	g_return_val_if_fail (LRG_IS_WIRING (self), NULL);
	return self->controls;
}

/* What control logic can ask of a part: "Tank.level". */
static gboolean
read_meter (const gchar *name,
            gdouble     *value,
            gpointer     data)
{
#define AT(field) G_STRUCT_OFFSET (LrgWiringReading, field)
	static const struct { const gchar *name; gsize offset; gboolean whole; } meters[] = {
		{ "volts", AT (volts), FALSE }, { "amps", AT (amps), FALSE }, { "watts", AT (watts), FALSE }, { "share", AT (share), FALSE },
		{ "hertz", AT (hertz), FALSE }, { "astray", AT (astray), FALSE }, { "casing", AT (casing), FALSE }, { "kelvin", AT (kelvin), FALSE },
		{ "worn", AT (worn), FALSE }, { "level", AT (level), FALSE }, { "closed", AT (closed), TRUE }, { "broken", AT (broken), TRUE },
		{ "harm", AT (harm), TRUE }
	};
#undef AT
	LrgWiring        *self = data;
	const gchar      *dot = strrchr (name, '.');
	g_autofree gchar *part = NULL;
	LrgWiringReading  reading;
	guint             i;

	G_STATIC_ASSERT (sizeof (LrgWiringHarm) == sizeof (gint) && sizeof (gboolean) == sizeof (gint));

	if (dot == NULL)
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS (meters) && strcmp (meters[i].name, dot + 1) != 0; i++)
		;
	if (i == G_N_ELEMENTS (meters))
		return FALSE;
	part = g_strndup (name, (gsize) (dot - name));
	if (!lrg_wiring_read (self, lrg_wiring_find (self, part), &reading))
		return FALSE;
	*value = meters[i].whole ? (gdouble) *(const gint *) G_STRUCT_MEMBER_P (&reading, meters[i].offset) :
	         *(const gdouble *) G_STRUCT_MEMBER_P (&reading, meters[i].offset);
	return TRUE;
}

/* The logic, by what the meters show, and then all that it switches. */
static void
control (LrgWiring *self,
         gdouble    seconds)
{
	guint i;

	lrg_control_net_step (self->controls, seconds);
	if (self->told)
		return;
	for (i = 1; i < self->items->len; i++)
	{
		Item         *item = ITEM (self, i);
		const guint64 changes = _lrg_control_net_get_changes (self->controls) + 1;
		gboolean      closed = TRUE;
		gboolean      broken = FALSE;
		gboolean      on;

		if (item->name == NULL || item->is.control == NULL || *item->is.control == '\0')
			continue;
		if (item->signal_of != changes)
		{
			item->signal = _lrg_control_net_find (self->controls, item->is.control, &item->signal_not);
			item->signal_of = changes;
		}
		if (item->signal != NULL)
			on = _lrg_control_net_is_found_on (self->controls, item->signal, item->signal_not);
		else
		{
			gdouble value;

			/* a meter reads the parts, and what was switched just now */
			if (!lrg_control_net_get (self->controls, item->is.control, &value))
				continue;
			on = value >= 0.5;
		}
		if (item->main != 0)
			(void) _lrg_circuit_get_closed (self->circuit, item->main, &closed, &broken);
		else if (item->core[LIVE] != 0)
		{
			(void) _lrg_circuit_get_closed (self->circuit, item->core[LIVE], &closed, &broken);
			broken = item->harm != 0;
		}
		if (closed != on && !broken)
			(void) lrg_wiring_set_closed (self, ID (item->serial, i), on);
	}
}

/* ==========================================================================
 * Time
 * ========================================================================== */

static void
note (LrgWiring *self,
      guint      slot,
      guint      harm,
      gdouble    joules)
{
	const Event event = { ID (ITEM (self, slot)->serial, slot), harm, joules };

	g_array_append_val (self->events, event);
}

/* What the temperature of a cable does to its insulation: it ages and burns. */
static void
wear_cable (LrgWiring *self,
            Item      *item,
            gdouble    seconds)
{
	item->burn_watts = 0.0;
	if (item->through > 0.0 && !self->told)
	{
		/* its inner face is as hot as the conductor */
		const gdouble hot = item->kelvin[0];

		if (item->worn < 1.0)
			item->worn += seconds * (lrg_det_exp (G_LN2 * MIN ((hot - item->lasts[0]) / LIFE_HALVES, 200.0)) / LIFE +
			                         lrg_det_exp (G_LN2 * MIN ((hot - item->lasts[1]) / SHORT_HALVES, 200.0)) / SHORT_LIFE);
		if (item->lights > 0.0 && item->kelvin[1] >= item->lights && item->burnt < 1.0)
		{
			const gdouble more = MIN (seconds / BURNS_FOR, 1.0 - item->burnt);

			item->burnt += more;
			item->worn = 1.0;
			if (seconds > 0.0)
				item->burn_watts = more * item->fuel * item->is.length / seconds;
			self->heat.burnt += more * item->fuel * item->is.length;
		}
		item->worn = MIN (item->worn, 1.0);
	}
}

/* And what follows from that: it fails, or its metal melts. */
static void
break_cable (LrgWiring *self,
             guint      slot)
{
	Item       *item = ITEM (self, slot);
	guint       harm = item->harm;
	gdouble     told;

	if (item->burnt > 0.0)
		harm |= LRG_WIRING_HARM_BURNT;
	if (item->worn >= 1.0 && item->is.cores > 1)
		harm |= LRG_WIRING_HARM_SHORT;
	if (item->kelvin[0] >= item->melts)
		harm |= LRG_WIRING_HARM_CUT;
	if (self->told)
		harm = item->harm;
	told = ohms_now (item, 0, item->told);
	if (fabs (ohms_now (item, 1, item->kelvin[0]) - told) > STALE * told)
	{
		item->told = item->kelvin[0];
		if (harm == item->harm)
			tell_ohms (self, item);
	}
	if (harm == item->harm)
		return;
	/* it is hottest in its middle, where nothing leads its heat away */
	if ((item->harm & (LRG_WIRING_HARM_CUT | LRG_WIRING_HARM_SHORT)) == 0)
		item->where = 0.5;
	if ((harm & ~item->harm & LRG_WIRING_HARM_CUT) != 0)
		strike (self, item, item->core[LIVE]);
	note (self, slot, harm & ~item->harm, 0.0);
	item->harm = harm;
	(void) make_break (self, item);
}

static void
warm_cable (LrgWiring *self,
            Item      *item,
            gdouble    seconds)
{
	const gdouble     ambient = item->ambient > 0.0 ? item->ambient : self->ambient;
	gdouble           watts = 0.0;    /* by the metre */
	gdouble           off;
	guint             k;

	/* what the circuit lost in it, so that each joule is there once */
	for (k = 0; k < N_CORES; k++)
	{
		if (item->core[k] != 0)
			watts += _lrg_circuit_get_watts (self->circuit, item->core[k]);
		if (item->far[k] != 0)
			watts += _lrg_circuit_get_watts (self->circuit, item->far[k]);
	}
	item->fault_watts = 0.0;
	for (k = 0; k < G_N_ELEMENTS (item->fault); k++)
		if (item->fault[k] != 0)
			item->fault_watts += _lrg_circuit_get_watts (self->circuit, item->fault[k]);
	/* nothing burns on what creeps through open contacts */
	if (item->fault_watts < 1e-3)
		item->fault_watts = 0.0;
	item->spark += item->fault_watts * seconds;
	watts /= item->is.length;
	if (watts >= 1e-9 || fabs (item->kelvin[0] - ambient) >= 1e-3 || fabs (item->kelvin[1] - ambient) >= 1e-3)
	{
		/* Both temperatures at the end of the step, which holds for steps of any length. */
		if (item->through > 0.0)
		{
			gdouble a;
			gdouble b;
			gdouble p;
			gdouble q;
			gdouble d;
			const gdouble c = seconds * item->through;

			off = gives_off (item, item->kelvin[1], ambient);
			a = item->capacity[0] + c;
			b = item->capacity[1] + c + seconds * off;
			p = item->capacity[0] * item->kelvin[0] + seconds * watts;
			q = item->capacity[1] * item->kelvin[1] + seconds * off * ambient;
			d = a * b - c * c;
			item->kelvin[0] = (p * b + q * c) / d;
			item->kelvin[1] = (q * a + p * c) / d;
		}
		else
		{
			off = gives_off (item, item->kelvin[0], ambient);
			item->kelvin[0] = (item->capacity[0] * item->kelvin[0] + seconds * (watts + off * ambient)) / (item->capacity[0] + seconds * off);
			item->kelvin[1] = item->kelvin[0];
		}
		self->heat.made += watts * item->is.length * seconds;
		self->heat.given += off * (item->kelvin[1] - ambient) * item->is.length * seconds;
		/* what would be hotter than a flash of metal vapour has gone with it */
		for (k = 0; k < 2; k++)
			if (item->kelvin[k] > MOST_KELVIN)
			{
				self->heat.given += item->is.length * item->capacity[k] * (item->kelvin[k] - MOST_KELVIN);
				item->kelvin[k] = MOST_KELVIN;
			}
	}
	wear_cable (self, item, seconds);
}

void
lrg_wiring_step (LrgWiring *self,
                 gdouble    seconds)
{
	g_autoptr(GArray) events = NULL;
	guint             i;

	g_return_if_fail (LRG_IS_WIRING (self));
	g_return_if_fail (isfinite (seconds) && seconds >= 0.0);
	/* a handler may not let time pass within a step */
	g_return_if_fail (self->events == NULL);

	/* who hears that logic changed may take this away */
	g_object_ref (self);
	join_all (self);
	control (self, seconds);
	join_all (self);
	(void) lrg_circuit_solve (self->circuit);
	events = self->events = g_array_new (FALSE, FALSE, sizeof (Event));
	for (i = 1; i < self->items->len; i++)
	{
		Item *item = ITEM (self, i);

		if (item->metal != NULL)
			warm_cable (self, item, seconds);
		if (item->spark > 0.0)
		{
			note (self, i, 0, item->spark);
			self->heat.sparks += item->spark;
			item->spark = 0.0;
		}
	}
	/* last, as whoever hears its signals may change anything */
	lrg_circuit_step (self->circuit, seconds);
	/* the circuit counts the step by what it was, so only now it becomes another */
	for (i = 1; i < self->items->len; i++)
		if (ITEM (self, i)->metal != NULL)
			break_cable (self, i);
	for (i = 0; i < events->len; i++)
	{
		const Event      *event = &g_array_index (events, Event, i);
		const Item       *item = find_item (self, event->id);
		g_autofree gchar *name = item != NULL ? g_strdup (item->name) : NULL;

		if (name == NULL)
			continue;
		if (event->harm != 0)
			g_signal_emit (self, signals[SIGNAL_HARMED], 0, event->id, name, event->harm);
		else
			g_signal_emit (self, signals[SIGNAL_SPARK], 0, event->id, name, item->metal != NULL && item->harm != 0 ? item->where : 0.0, event->joules);
	}
	self->events = NULL;
	g_object_unref (self);
}

static void
on_opened (LrgCircuit *circuit,
           guint       part,
           gpointer    data)
{
	LrgWiring *self = data;
	guint      i;

	(void) circuit;
	for (i = 1; i < self->items->len; i++)
		if (ITEM (self, i)->name != NULL && ITEM (self, i)->main == part)
		{
			g_autofree gchar *name = g_strdup (ITEM (self, i)->name);

			g_signal_emit (self, signals[SIGNAL_OPENED], 0, ID (ITEM (self, i)->serial, i), name);
			return;
		}
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static const gchar *
nick_of (GType type,
         gint  value)
{
	g_autoptr(GEnumClass) klass = g_type_class_ref (type);
	const GEnumValue     *it = g_enum_get_value (klass, value);

	return it != NULL ? it->value_nick : "";
}

static gboolean
value_of (GType        type,
          const gchar *nick,
          gint        *out)
{
	g_autoptr(GEnumClass) klass = g_type_class_ref (type);
	g_autofree gchar     *low = nick != NULL ? g_ascii_strdown (nick, -1) : NULL;
	const GEnumValue     *it = low != NULL ? g_enum_get_value_by_nick (klass, low) : NULL;

	if (it != NULL)
		*out = it->value;
	return it != NULL;
}

static gboolean
read_field (const Field   *field,
            YamlNode      *node,
            LrgWiringPart *part,
            gint          *curve)
{
	const gchar *text = yaml_node_get_node_type (node) == YAML_NODE_SCALAR ? yaml_node_get_scalar (node) : NULL;
	gpointer     at = G_STRUCT_MEMBER_P (part, field->offset);
	gchar       *end = NULL;

	if (text == NULL)
		return FALSE;
	switch (field->type)
	{
	case DOUBLE:
		*(gdouble *) at = g_ascii_strtod (text, &end);
		return end != text && *end == '\0';
	case UINT:
		{
			guint64 value = 0;

			if (!g_ascii_string_to_unsigned (text, 10, 0, G_MAXUINT, &value, NULL))
				return FALSE;
			*(guint *) at = (guint) value;
			return TRUE;
		}
	case BOOL:
		if (strcmp (text, "true") != 0 && strcmp (text, "false") != 0)
			return FALSE;
		*(gboolean *) at = *text == 't';
		return TRUE;
	case TEXT:
		*(const gchar **) at = text;
		return TRUE;
	case CURVE:
	default:
		return value_of (LRG_TYPE_CIRCUIT_CURVE, text, curve);
	}
}

/* What a file calls @name: a part of it, the @feed, or one that is there already. */
static gchar *
name_from_file (YamlMapping *parts,
                const gchar *name,
                const gchar *prefix,
                const gchar *feed)
{
	g_autofree gchar *base = g_strdup (name);
	gchar            *dot;

	if (name == NULL)
		return NULL;
	if (!yaml_mapping_has_member (parts, name))
	{
		dot = strrchr (base, '.');
		if (dot != NULL && (strcmp (dot, ".in") == 0 || strcmp (dot, ".out") == 0))
			*dot = '\0';
		if (!yaml_mapping_has_member (parts, base))
			return g_strdup (feed != NULL && strcmp (name, "feed") == 0 ? feed : name);
	}
	return prefix != NULL && *prefix != '\0' ? g_strconcat (prefix, "/", name, NULL) : g_strdup (name);
}

/* The same for one or more names in control logic: "Float, !Stop, Tank.level". */
static gchar *
signals_from_file (YamlMapping *parts,
                   YamlMapping *blocks,
                   const gchar *text,
                   const gchar *prefix,
                   const gchar *feed)
{
	GString      *out;
	g_auto(GStrv) names = NULL;
	guint         i;

	if (text == NULL)
		return NULL;
	out = g_string_new (NULL);
	names = g_strsplit (text, ",", -1);
	for (i = 0; names[i] != NULL; i++)
	{
		const gchar      *name = g_strstrip (names[i]);
		g_autofree gchar *base = NULL;
		gchar            *dot;

		if (i > 0)
			g_string_append (out, ", ");
		if (*name == '!')
		{
			g_string_append_c (out, '!');
			for (name++; g_ascii_isspace (*name); name++)
				;
		}
		base = g_strdup (name);
		dot = strrchr (base, '.');
		if (blocks == NULL || !yaml_mapping_has_member (blocks, name))
		{
			if (dot != NULL)
				*dot = '\0';
			if (dot != NULL && parts != NULL && yaml_mapping_has_member (parts, base))
				dot = NULL;
			else if (dot != NULL && feed != NULL && strcmp (base, "feed") == 0)
			{
				g_string_append_printf (out, "%s.%s", feed, dot + 1);
				continue;
			}
			else
			{
				g_string_append (out, name);
				continue;
			}
		}
		if (prefix != NULL && *prefix != '\0')
			g_string_append_printf (out, "%s/", prefix);
		g_string_append (out, name);
	}
	return g_string_free (out, FALSE);
}

/* What a scalar or a list of them says, with commas between. */
static gchar *
read_names (YamlNode *node)
{
	if (yaml_node_get_node_type (node) == YAML_NODE_SCALAR)
		return g_strdup (yaml_node_get_scalar (node));
	if (yaml_node_get_node_type (node) == YAML_NODE_SEQUENCE)
	{
		YamlSequence *list = yaml_node_get_sequence (node);
		GString      *out = g_string_new (NULL);
		guint         i;

		for (i = 0; i < yaml_sequence_get_length (list); i++)
		{
			YamlNode *one = yaml_sequence_get_element (list, i);

			if (one == NULL || yaml_node_get_node_type (one) != YAML_NODE_SCALAR)
			{
				g_string_free (out, TRUE);
				return NULL;
			}
			g_string_append_printf (out, "%s%s", i > 0 ? ", " : "", yaml_node_get_scalar (one));
		}
		return g_string_free (out, FALSE);
	}
	return NULL;
}

/* The numbers of a block by their names in files. */
#define AT(name) G_STRUCT_OFFSET (LrgControlPart, name)
static const struct { const gchar *key; gsize offset; } block_numbers[] = {
	{ "value", AT (value) }, { "band", AT (band) }, { "seconds", AT (seconds) }, { "seconds-off", AT (seconds_off) }, { "least", AT (least) }
};
#undef AT

static gboolean
load_block (LrgWiring    *self,
            YamlMapping  *parts,
            YamlMapping  *blocks,
            const gchar  *name,
            const gchar  *prefix,
            const gchar  *feed,
            GPtrArray    *added,
            GError      **error)
{
	YamlNode         *node = yaml_mapping_get_member (blocks, name);
	YamlMapping      *map = node != NULL && yaml_node_get_node_type (node) == YAML_NODE_MAPPING ? yaml_node_get_mapping (node) : NULL;
	g_autoptr(GList)  keys = NULL;
	g_autofree gchar *whole = prefix != NULL && *prefix != '\0' ? g_strconcat (prefix, "/", name, NULL) : g_strdup (name);
	g_autofree gchar *inputs = NULL;
	g_autofree gchar *needs = NULL;
	g_autoptr(GError) local = NULL;
	LrgControlPart    part;
	GList            *l;
	gint              kind = 0;
	guint             i;

	if (map == NULL || !yaml_mapping_has_member (map, "kind") ||
	    !value_of (LRG_TYPE_CONTROL_KIND, yaml_node_get_scalar (yaml_mapping_get_member (map, "kind")), &kind))
	{
		g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_FILE, "\"%s\" has no kind of control, or one that is not known", name);
		return FALSE;
	}
	lrg_control_part_init (&part, (LrgControlKind) kind);
	keys = yaml_mapping_get_members (map);
	for (l = keys; l != NULL; l = l->next)
	{
		const gchar      *key = l->data;
		YamlNode         *what = yaml_mapping_get_member (map, key);
		g_autofree gchar *text = read_names (what);
		gchar            *end = NULL;

		if (strcmp (key, "kind") == 0)
			continue;
		if (text != NULL && strcmp (key, "inputs") == 0)
		{
			g_free (inputs);
			part.inputs = inputs = signals_from_file (parts, blocks, text, prefix, feed);
			continue;
		}
		if (text != NULL && strcmp (key, "needs") == 0)
		{
			g_free (needs);
			part.needs = needs = signals_from_file (parts, blocks, text, prefix, feed);
			continue;
		}
		for (i = 0; i < G_N_ELEMENTS (block_numbers) && strcmp (block_numbers[i].key, key) != 0; i++)
			;
		if (i < G_N_ELEMENTS (block_numbers) && text != NULL)
			*(gdouble *) G_STRUCT_MEMBER_P (&part, block_numbers[i].offset) = g_ascii_strtod (text, &end);
		if (end == NULL || end == text || *end != '\0')
		{
			g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_FILE, "\"%s\": what is \"%s\" to be?", name, key);
			return FALSE;
		}
	}
	if (!lrg_control_net_add (self->controls, whole, &part, &local))
	{
		g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_FILE, "%s", local->message);
		return FALSE;
	}
	g_ptr_array_add (added, g_steal_pointer (&whole));
	return TRUE;
}

static gboolean
load_part (LrgWiring    *self,
           YamlMapping  *parts,
           YamlMapping  *blocks,
           const gchar  *name,
           const gchar  *prefix,
           const gchar  *feed,
           GArray       *added,
           GError      **error)
{
	YamlNode           *node = yaml_mapping_get_member (parts, name);
	YamlMapping        *map = node != NULL && yaml_node_get_node_type (node) == YAML_NODE_MAPPING ? yaml_node_get_mapping (node) : NULL;
	g_autoptr(GList)    keys = NULL;
	g_autofree gchar   *whole = name_from_file (parts, name, prefix, NULL);
	g_autofree gchar   *from = NULL;
	g_autofree gchar   *to = NULL;
	g_autofree gchar   *by = NULL;
	g_autoptr(GError)   local = NULL;
	LrgWiringPart       part;
	GList              *l;
	gint                kind = 0;
	gint                curve;
	guint               id;
	guint               i;

	if (map == NULL || !yaml_mapping_has_member (map, "kind") ||
	    !value_of (LRG_TYPE_WIRING_KIND, yaml_node_get_scalar (yaml_mapping_get_member (map, "kind")), &kind))
	{
		g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_FILE, "\"%s\" has no kind, or one that is not known", name);
		return FALSE;
	}
	lrg_wiring_part_init (&part, (LrgWiringKind) kind);
	curve = part.curve;
	keys = yaml_mapping_get_members (map);
	for (l = keys; l != NULL; l = l->next)
	{
		const gchar *key = l->data;

		if (strcmp (key, "kind") == 0)
			continue;
		for (i = 0; i < G_N_ELEMENTS (fields) && strcmp (fields[i].key, key) != 0; i++)
			;
		if (i == G_N_ELEMENTS (fields) || (fields[i].kinds & 1u << kind) == 0)
		{
			g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_FILE, "\"%s\": a %s has no \"%s\"", name, nick_of (LRG_TYPE_WIRING_KIND, kind), key);
			return FALSE;
		}
		if (!read_field (&fields[i], yaml_mapping_get_member (map, key), &part, &curve))
		{
			g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_FILE, "\"%s\": what is \"%s\" to be?", name, key);
			return FALSE;
		}
	}
	part.curve = (LrgCircuitCurve) curve;
	part.from = from = name_from_file (parts, part.from, prefix, feed);
	part.to = to = name_from_file (parts, part.to, prefix, feed);
	part.control = by = signals_from_file (parts, blocks, part.control, prefix, feed);
	id = lrg_wiring_add (self, whole, &part, &local);
	if (id == 0)
	{
		g_propagate_prefixed_error (error, g_steal_pointer (&local), "\"%s\": ", name);
		return FALSE;
	}
	g_array_append_val (added, id);
	return TRUE;
}

gboolean
lrg_wiring_load_data (LrgWiring    *self,
                      const gchar  *data,
                      const gchar  *prefix,
                      const gchar  *feed,
                      GError      **error)
{
	g_autoptr(YamlParser) parser = yaml_parser_new ();
	g_autoptr(GError)     local = NULL;
	g_autoptr(GArray)     added = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autoptr(GPtrArray)  added_blocks = g_ptr_array_new_with_free_func (g_free);
	g_autoptr(GList)      names = NULL;
	g_autoptr(GList)      block_names = NULL;
	YamlNode             *root;
	YamlNode             *node;
	YamlMapping          *top;
	YamlMapping          *parts;
	YamlMapping          *blocks;
	GList                *l;
	gboolean              good = TRUE;
	guint                 i;

	g_return_val_if_fail (LRG_IS_WIRING (self), FALSE);
	g_return_val_if_fail (data != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!yaml_parser_load_from_data (parser, data, -1, &local))
	{
		g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_FILE, "%s", local->message);
		return FALSE;
	}
	root = yaml_parser_get_root (parser);
	top = root != NULL && yaml_node_get_node_type (root) == YAML_NODE_MAPPING ? yaml_node_get_mapping (root) : NULL;
	node = top != NULL ? yaml_mapping_get_member (top, "type") : NULL;
	if (node == NULL || g_strcmp0 (yaml_node_get_scalar (node), "circuit") != 0)
	{
		g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_FILE, "This is no circuit: it has no \"type: circuit\"");
		return FALSE;
	}
	node = yaml_mapping_get_member (top, "controls");
	if (node != NULL && yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
	{
		g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_FILE, "\"controls\" is no list of names");
		return FALSE;
	}
	blocks = node != NULL ? yaml_node_get_mapping (node) : NULL;
	node = yaml_mapping_get_member (top, "parts");
	if (node == NULL ? blocks == NULL : yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
	{
		g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_FILE, "There are no \"parts\"");
		return FALSE;
	}
	parts = node != NULL ? yaml_node_get_mapping (node) : NULL;
	names = parts != NULL ? yaml_mapping_get_members (parts) : NULL;
	for (l = names; good && l != NULL; l = l->next)
		good = load_part (self, parts, blocks, l->data, prefix, feed, added, error);
	block_names = blocks != NULL ? yaml_mapping_get_members (blocks) : NULL;
	for (l = block_names; good && l != NULL; l = l->next)
		good = load_block (self, parts, blocks, l->data, prefix, feed, added_blocks, error);
	/* all or nothing */
	for (i = added->len; !good && i > 0; i--)
		(void) lrg_wiring_remove (self, g_array_index (added, guint, i - 1));
	for (i = 0; !good && i < added_blocks->len; i++)
		(void) lrg_control_net_remove (self->controls, g_ptr_array_index (added_blocks, i));
	return good;
}

gboolean
lrg_wiring_load_file (LrgWiring    *self,
                      const gchar  *path,
                      const gchar  *prefix,
                      const gchar  *feed,
                      GError      **error)
{
	g_autofree gchar *data = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail (LRG_IS_WIRING (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!g_file_get_contents (path, &data, NULL, &local))
	{
		g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_FILE, "%s", local->message);
		return FALSE;
	}
	if (!lrg_wiring_load_data (self, data, prefix, feed, &local))
	{
		g_propagate_prefixed_error (error, g_steal_pointer (&local), "%s: ", path);
		return FALSE;
	}
	return TRUE;
}

/* A text as YAML and JSON both read it. */
static void
write_text (GString     *out,
            const gchar *text)
{
	const gchar *c;

	g_string_append_c (out, '"');
	for (c = text; *c != '\0'; c++)
		if (*c == '"' || *c == '\\')
			g_string_append_printf (out, "\\%c", *c);
		else if ((guchar) *c < 0x20 || *c == 0x7f)
			g_string_append_printf (out, "\\x%02x", (guint) (guchar) *c);
		else
			g_string_append_c (out, *c);
	g_string_append_c (out, '"');
}

static void
write_blocks (LrgWiring *self,
              GString   *out)
{
	g_auto(GStrv) names = lrg_control_net_list (self->controls);
	guint         i;
	guint         k;

	if (names[0] != NULL)
		g_string_append (out, "controls:\n");
	for (i = 0; names[i] != NULL; i++)
	{
		LrgControlPart is;
		LrgControlPart plain;

		(void) lrg_control_net_get_part (self->controls, names[i], &is);
		lrg_control_part_init (&plain, is.kind);
		g_string_append (out, "  ");
		write_text (out, names[i]);
		g_string_append_printf (out, ": { kind: %s", nick_of (LRG_TYPE_CONTROL_KIND, is.kind));
		if (is.inputs != NULL && *is.inputs != '\0')
		{
			g_string_append (out, ", inputs: ");
			write_text (out, is.inputs);
		}
		if (is.needs != NULL && *is.needs != '\0')
		{
			g_string_append (out, ", needs: ");
			write_text (out, is.needs);
		}
		for (k = 0; k < G_N_ELEMENTS (block_numbers); k++)
		{
			const gdouble number = *(const gdouble *) G_STRUCT_MEMBER_P (&is, block_numbers[k].offset);
			gchar         text[G_ASCII_DTOSTR_BUF_SIZE];

			if (number != *(const gdouble *) G_STRUCT_MEMBER_P (&plain, block_numbers[k].offset))
				g_string_append_printf (out, ", %s: %s", block_numbers[k].key, g_ascii_dtostr (text, sizeof text, number));
		}
		g_string_append (out, " }\n");
	}
}

gchar *
lrg_wiring_to_data (LrgWiring *self)
{
	GString *out = g_string_new ("type: circuit\nparts:");
	guint    i;
	guint    k;
	gboolean any = FALSE;

	g_return_val_if_fail (LRG_IS_WIRING (self), NULL);

	for (i = 1; i < self->items->len; i++)
	{
		LrgWiringPart is;
		LrgWiringPart plain;

		if (ITEM (self, i)->name == NULL)
			continue;
		any = TRUE;
		(void) lrg_wiring_get (self, ID (ITEM (self, i)->serial, i), &is);
		lrg_wiring_part_init (&plain, is.kind);
		g_string_append (out, "\n  ");
		write_text (out, ITEM (self, i)->name);
		g_string_append_printf (out, ": { kind: %s", nick_of (LRG_TYPE_WIRING_KIND, is.kind));
		for (k = 0; k < G_N_ELEMENTS (fields); k++)
		{
			gconstpointer at = G_STRUCT_MEMBER_P (&is, fields[k].offset);
			gconstpointer usually = G_STRUCT_MEMBER_P (&plain, fields[k].offset);
			gchar         number[G_ASCII_DTOSTR_BUF_SIZE];

			if ((fields[k].kinds & 1u << is.kind) == 0)
				continue;
			switch (fields[k].type)
			{
			case DOUBLE:
				if (*(const gdouble *) at != *(const gdouble *) usually)
					g_string_append_printf (out, ", %s: %s", fields[k].key, g_ascii_dtostr (number, sizeof number, *(const gdouble *) at));
				break;
			case UINT:
				if (*(const guint *) at != *(const guint *) usually)
					g_string_append_printf (out, ", %s: %u", fields[k].key, *(const guint *) at);
				break;
			case BOOL:
				if (*(const gboolean *) at != *(const gboolean *) usually)
					g_string_append_printf (out, ", %s: %s", fields[k].key, *(const gboolean *) at ? "true" : "false");
				break;
			case TEXT:
				if (g_strcmp0 (*(const gchar *const *) at, *(const gchar *const *) usually) == 0)
					break;
				g_string_append_printf (out, ", %s: ", fields[k].key);
				write_text (out, *(const gchar *const *) at != NULL ? *(const gchar *const *) at : "");
				break;
			case CURVE:
			default:
				if (is.curve != plain.curve)
					g_string_append_printf (out, ", %s: %s", fields[k].key, nick_of (LRG_TYPE_CIRCUIT_CURVE, is.curve));
				break;
			}
		}
		g_string_append (out, " }");
	}
	g_string_append (out, any ? "\n" : " {}\n");
	write_blocks (self, out);
	return g_string_free (out, FALSE);
}

/* ==========================================================================
 * Saved games
 * ========================================================================== */

#define SAVE_TYPE "a{s(usssbbddddddudd)}"

gchar *
lrg_wiring_save (LrgWiring *self)
{
	GVariantBuilder     builder;
	g_autoptr(GVariant) all = NULL;
	guint               i;

	g_return_val_if_fail (LRG_IS_WIRING (self), NULL);

	join_all (self);
	g_variant_builder_init (&builder, G_VARIANT_TYPE (SAVE_TYPE));
	for (i = 1; i < self->items->len; i++)
	{
		const Item       *item = ITEM (self, i);
		LrgCircuitReading now;

		if (item->name == NULL)
			continue;
		look_at (self, item, &now);
		g_variant_builder_add (&builder, "{s(usssbbddddddudd)}", item->name, (guint32) item->is.kind, item->is.from != NULL ? item->is.from : "",
		                       item->is.to != NULL ? item->is.to : "", "", now.closed, now.broken, now.worn, now.level, now.kelvin, item->kelvin[0],
		                       item->kelvin[1], item->is.kind == LRG_WIRING_KIND_SOURCE || item->is.kind == LRG_WIRING_KIND_MOTOR ? item->is.volts : item->is.watts,
		                       (guint32) item->harm, item->where, item->burnt);
	}
	all = g_variant_ref_sink (g_variant_builder_end (&builder));
	return g_variant_print (all, TRUE);
}

typedef struct
{
	guint32      kind;
	const gchar *from;
	const gchar *to;
	const gchar *rest;        /* room for what comes */
	gboolean     closed;
	gboolean     broken;
	gdouble      worn;
	gdouble      level;
	gdouble      kelvin;
	gdouble      cable[2];
	gdouble      given;
	guint32      harm;
	gdouble      where;
	gdouble      burnt;
} Saved;

#define ALL_HARM ((guint) (LRG_WIRING_HARM_CUT | LRG_WIRING_HARM_SHORT | LRG_WIRING_HARM_BURNT))

static gboolean
is_saved_sane (const Saved *s)
{
	return s->kind <= LRG_WIRING_KIND_MOTOR && is_from (s->worn, 0.0, 1.0) && is_from (s->level, 0.0, 1.0) && is_from (s->kelvin, 0.0, 1e4) &&
	       is_from (s->cable[0], 1.0, 1e4) && is_from (s->cable[1], 1.0, 1e4) && is_from (s->given, -1e12, 1e12) && s->harm <= ALL_HARM &&
	       is_from (s->where, 0.0, 1.0) && is_from (s->burnt, 0.0, 1.0) && !(s->closed && s->broken && s->kind != LRG_WIRING_KIND_CABLE);
}

#define UNPACK(s) &(s).kind, &(s).from, &(s).to, &(s).rest, &(s).closed, &(s).broken, &(s).worn, &(s).level, &(s).kelvin, &(s).cable[0], &(s).cable[1], &(s).given, &(s).harm, &(s).where, &(s).burnt

gboolean
lrg_wiring_load (LrgWiring     *self,
                 const gchar   *text,
                 gchar       ***unfit,
                 GError       **error)
{
	g_autoptr(GVariant)   all = NULL;
	g_autoptr(GError)     local = NULL;
	g_autoptr(GPtrArray)  not = g_ptr_array_new_with_free_func (g_free);
	g_autoptr(GHashTable) seen = g_hash_table_new (g_str_hash, g_str_equal);
	GVariantIter          iter;
	const gchar          *name;
	Saved                 s;
	guint                 i;
	gboolean              sane = TRUE;

	g_return_val_if_fail (LRG_IS_WIRING (self), FALSE);
	g_return_val_if_fail (text != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (unfit != NULL)
		*unfit = NULL;
	all = g_variant_parse (G_VARIANT_TYPE (SAVE_TYPE), text, NULL, NULL, &local);
	if (all != NULL)
	{
		g_variant_iter_init (&iter, all);
		while (sane && g_variant_iter_next (&iter, "{&s(u&s&s&sbbddddddudd)}", &name, UNPACK (s)))
			sane = is_saved_sane (&s) && g_hash_table_add (seen, (gpointer) name);
	}
	if (all == NULL || !sane)
	{
		g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_STATE, "What was saved of the wiring is damaged%s%s", local != NULL ? ": " : "",
		             local != NULL ? local->message : "");
		return FALSE;
	}
	g_variant_iter_init (&iter, all);
	while (g_variant_iter_next (&iter, "{&s(u&s&s&sbbddddddudd)}", &name, UNPACK (s)))
	{
		const guint   id = lrg_wiring_find (self, name);
		const Item   *item = find_item (self, id);
		LrgWiringKept kept = { 0 };

		if (item == NULL || (guint32) item->is.kind != s.kind)
		{
			g_ptr_array_add (not, g_strdup (name));
			continue;
		}
		(void) lrg_wiring_join (self, id, *s.from != '\0' ? s.from : NULL, *s.to != '\0' ? s.to : NULL);
		if (item->is.kind == LRG_WIRING_KIND_SOURCE || item->is.kind == LRG_WIRING_KIND_MOTOR)
			(void) lrg_wiring_set_volts (self, id, s.given);
		else
			(void) lrg_wiring_set_watts (self, id, s.given);
		kept.kind = item->is.kind;
		kept.now.closed = s.closed;
		kept.now.broken = s.broken;
		kept.now.worn = s.worn;
		kept.now.level = s.level;
		kept.now.kelvin = s.kelvin;
		kept.kelvin[0] = s.cable[0];
		kept.kelvin[1] = s.cable[1];
		kept.harm = s.harm;
		kept.where = s.where;
		kept.burnt = s.burnt;
		_lrg_wiring_put_back (self, id, &kept);
	}
	for (i = 1; i < self->items->len; i++)
	{
		/* a plug that was put back was not pulled */
		ITEM (self, i)->spark = 0.0;
		if (ITEM (self, i)->name != NULL && !g_hash_table_contains (seen, ITEM (self, i)->name))
			g_ptr_array_add (not, g_strdup (ITEM (self, i)->name));
	}
	if (unfit != NULL && not->len > 0)
	{
		g_ptr_array_add (not, NULL);
		*unfit = (gchar **) g_ptr_array_free (g_steal_pointer (&not), FALSE);
	}
	return TRUE;
}

gboolean
_lrg_wiring_keep (LrgWiring     *self,
                  guint          id,
                  LrgWiringKept *out)
{
	const Item *item = find_item (self, id);

	if (item == NULL)
		return FALSE;
	out->kind = item->is.kind;
	look_at (self, item, &out->now);
	out->kelvin[0] = item->kelvin[0];
	out->kelvin[1] = item->kelvin[1];
	out->harm = item->harm;
	out->where = item->where;
	out->burnt = item->burnt;
	return TRUE;
}

void
_lrg_wiring_put_back (LrgWiring           *self,
                      guint                id,
                      const LrgWiringKept *kept)
{
	Item *item = find_item (self, id);

	if (item == NULL || item->is.kind != kept->kind)
		return;
	if (item->main != 0)
		(void) _lrg_circuit_put (self->circuit, item->main, &kept->now);
	else if (item->core[LIVE] != 0)
		(void) lrg_circuit_set_closed (self->circuit, item->core[LIVE], kept->now.closed);
	/* what it holds from here on is counted from here on */
	self->heat.given += holds (item);
	item->kelvin[0] = kept->kelvin[0];
	item->kelvin[1] = kept->kelvin[1];
	self->heat.given -= holds (item);
	if (item->metal == NULL)
		return;
	item->told = item->kelvin[0];
	item->worn = kept->now.worn;
	item->burnt = kept->burnt;
	item->harm = kept->harm;
	item->where = item->harm != 0 ? CLAMP (kept->where, CLOSEST, 1.0 - CLOSEST) : 0.0;
	(void) make_break (self, item);
}

/* ==========================================================================
 * LrgElectricNet
 * ========================================================================== */

void
_lrg_wiring_set_told (LrgWiring *self,
                      gboolean   told,
                      gboolean   telling)
{
	self->told = told;
	self->telling = telling;
	_lrg_circuit_set_told (self->circuit, told);
	_lrg_control_net_set_told (self->controls, told);
}

void
_lrg_wiring_tell (LrgWiring           *self,
                  guint                id,
                  const LrgWiringKept *is)
{
	Item          *item = find_item (self, id);
	LrgWiringKept  was;

	if (item == NULL || item->is.kind != is->kind || !_lrg_wiring_keep (self, id, &was))
		return;
	if (was.now.closed == is->now.closed && was.harm == is->harm && was.where == is->where &&
	    (item->main == 0 || (was.now.broken == is->now.broken && was.now.level == is->now.level)))
	{
		self->heat.given += holds (item);
		item->kelvin[0] = is->kelvin[0];
		item->kelvin[1] = is->kelvin[1];
		self->heat.given -= holds (item);
		item->worn = is->now.worn;
		item->burnt = is->burnt;
		/* nothing flows otherwise for it: nothing has to be reckoned anew */
		if (item->main != 0)
			_lrg_circuit_set_worn (self->circuit, item->main, is->now.worn);
		return;
	}
	if ((was.now.closed && !is->now.closed && (is->kind == LRG_WIRING_KIND_SWITCH || is->kind == LRG_WIRING_KIND_CABLE)) ||
	    (is->harm & ~was.harm & LRG_WIRING_HARM_CUT) != 0)
		strike (self, item, item->main != 0 ? item->main : item->core[LIVE]);
	_lrg_wiring_put_back (self, id, is);
}

void
_lrg_wiring_say (LrgWiring   *self,
                 const gchar *name,
                 gboolean     opened,
                 guint        harm)
{
	const guint id = lrg_wiring_find (self, name);

	g_object_ref (self);
	if (id != 0 && opened)
		g_signal_emit (self, signals[SIGNAL_OPENED], 0, id, name);
	if (id != 0 && harm != 0 && lrg_wiring_find (self, name) == id)
		g_signal_emit (self, signals[SIGNAL_HARMED], 0, id, name, harm);
	g_object_unref (self);
}

/* ==========================================================================
 * LrgSimStateful
 * ========================================================================== */

static const gchar *
lrg_wiring_get_state_id (LrgSimStateful *stateful)
{
	return "wiring";
}

/* The numbers in the circuit, in the order in which they are written. */
static guint
list_numbers (Item  *item,
              guint *out[])
{
	guint n = 0;
	guint p;
	guint k;

	for (p = 0; p < N_PORTS; p++)
		for (k = 0; k < N_CORES; k++)
			out[n++] = &item->port[p][k];
	for (p = 0; p < N_PORTS; p++)
		for (k = 0; k < N_CORES; k++)
			out[n++] = &item->end[p][k];
	out[n++] = &item->main;
	for (k = 0; k < N_CORES; k++)
	{
		out[n++] = &item->core[k];
		out[n++] = &item->far[k];
		out[n++] = &item->across[k];
	}
	out[n++] = &item->fault[0];
	out[n++] = &item->fault[1];
	out[n++] = &item->bond[0];
	out[n++] = &item->bond[1];
	for (p = 0; p < N_PORTS; p++)
		for (k = 0; k < N_CORES; k++)
			out[n++] = &item->contact[p][k];
	return n;
}

#define N_NODES   (N_PORTS * N_CORES)
#define N_NUMBERS (3 * N_NODES + 1 + 3 * N_CORES + 2 + 2)

static void
lrg_wiring_save_state (LrgSimStateful *stateful,
                       LrgStateBuffer *buffer)
{
	LrgWiring *self = LRG_WIRING (stateful);
	guint      i;
	guint      k;

	join_all (self);
	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_double (buffer, self->ambient);
	lrg_state_buffer_write_double (buffer, self->heat.made);
	lrg_state_buffer_write_double (buffer, self->heat.sparks);
	lrg_state_buffer_write_double (buffer, self->heat.burnt);
	lrg_state_buffer_write_double (buffer, self->heat.given);
	lrg_state_buffer_write_uint32 (buffer, self->items->len);
	for (i = 1; i < self->items->len; i++)
	{
		Item  *item = ITEM (self, i);
		guint *numbers[N_NUMBERS];

		lrg_state_buffer_write_uint32 (buffer, item->serial << 1 | (item->name != NULL ? 1u : 0u));
		if (item->name == NULL)
			continue;
		lrg_state_buffer_write_string (buffer, item->name);
		lrg_state_buffer_write_uint8 (buffer, (guint8) item->is.kind);
		for (k = 0; k < G_N_ELEMENTS (fields); k++)
		{
			gconstpointer at = G_STRUCT_MEMBER_P (&item->is, fields[k].offset);

			if (fields[k].type == DOUBLE)
				lrg_state_buffer_write_double (buffer, *(const gdouble *) at);
			else if (fields[k].type == TEXT)
				lrg_state_buffer_write_string (buffer, *(const gchar *const *) at);
			else if (fields[k].type == CURVE)
				lrg_state_buffer_write_uint32 (buffer, (guint32) item->is.curve);
			else
				lrg_state_buffer_write_uint32 (buffer, *(const guint *) at);
		}
		(void) list_numbers (item, numbers);
		for (k = 0; k < N_NUMBERS; k++)
			lrg_state_buffer_write_uint32 (buffer, *numbers[k]);
		for (k = 0; k < N_PORTS; k++)
		{
			lrg_state_buffer_write_uint32 (buffer, item->joined[k]);
			lrg_state_buffer_write_uint32 (buffer, item->at[k]);
		}
		lrg_state_buffer_write_double (buffer, item->ambient);
		lrg_state_buffer_write_double (buffer, item->kelvin[0]);
		lrg_state_buffer_write_double (buffer, item->kelvin[1]);
		lrg_state_buffer_write_double (buffer, item->told);
		lrg_state_buffer_write_uint32 (buffer, item->harm);
		lrg_state_buffer_write_double (buffer, item->where);
		lrg_state_buffer_write_double (buffer, item->worn);
		lrg_state_buffer_write_double (buffer, item->burnt);
		lrg_state_buffer_write_double (buffer, item->start);
		lrg_state_buffer_write_double (buffer, item->spark);
		lrg_state_buffer_write_double (buffer, item->fault_watts);
		lrg_state_buffer_write_double (buffer, item->burn_watts);
	}
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->circuit), buffer);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->controls), buffer);
}

static gboolean
read_item (LrgStateBuffer *buffer,
           Item           *item)
{
	guint *numbers[N_NUMBERS];
	guint  k;

	item->name = lrg_state_buffer_read_string (buffer);
	item->is.kind = (LrgWiringKind) lrg_state_buffer_read_uint8 (buffer);
	for (k = 0; k < G_N_ELEMENTS (fields); k++)
	{
		gpointer at = G_STRUCT_MEMBER_P (&item->is, fields[k].offset);

		if (fields[k].type == DOUBLE)
			*(gdouble *) at = lrg_state_buffer_read_double (buffer);
		else if (fields[k].type == TEXT)
			*(gchar **) at = lrg_state_buffer_read_string (buffer);
		else if (fields[k].type == CURVE)
			item->is.curve = (LrgCircuitCurve) lrg_state_buffer_read_uint32 (buffer);
		else
			*(guint *) at = lrg_state_buffer_read_uint32 (buffer);
	}
	(void) list_numbers (item, numbers);
	for (k = 0; k < N_NUMBERS; k++)
		*numbers[k] = lrg_state_buffer_read_uint32 (buffer);
	for (k = 0; k < N_PORTS; k++)
	{
		item->joined[k] = lrg_state_buffer_read_uint32 (buffer);
		item->at[k] = lrg_state_buffer_read_uint32 (buffer);
	}
	item->ambient = lrg_state_buffer_read_double (buffer);
	item->kelvin[0] = lrg_state_buffer_read_double (buffer);
	item->kelvin[1] = lrg_state_buffer_read_double (buffer);
	item->told = lrg_state_buffer_read_double (buffer);
	item->harm = lrg_state_buffer_read_uint32 (buffer);
	item->where = lrg_state_buffer_read_double (buffer);
	item->worn = lrg_state_buffer_read_double (buffer);
	item->burnt = lrg_state_buffer_read_double (buffer);
	item->start = lrg_state_buffer_read_double (buffer);
	item->spark = lrg_state_buffer_read_double (buffer);
	item->fault_watts = lrg_state_buffer_read_double (buffer);
	item->burn_watts = lrg_state_buffer_read_double (buffer);
	return item->name != NULL && *item->name != '\0' && g_utf8_validate (item->name, -1, NULL) && check (&item->is, NULL) &&
	       (guint) item->is.curve <= LRG_CIRCUIT_CURVE_D && item->at[IN] < N_PORTS && item->at[OUT] < N_PORTS &&
	       is_from (item->ambient, 0.0, 5000.0) && is_from (item->kelvin[0], 1.0, 6000.0) && is_from (item->kelvin[1], 1.0, 6000.0) &&
	       is_from (item->told, 1.0, 6000.0) && item->harm <= ALL_HARM && (item->harm == 0 || item->is.kind == LRG_WIRING_KIND_CABLE) &&
	       is_from (item->where, 0.0, 1.0) && is_from (item->worn, 0.0, 1.0) && is_from (item->burnt, 0.0, 1.0) && is_from (item->start, 1.0, 6000.0) &&
	       is_from (item->spark, 0.0, 1e15) && is_from (item->fault_watts, 0.0, 1e15) && is_from (item->burn_watts, 0.0, 1e15);
}

/* Whether all numbers of @item are those of something in @circuit. */
static gboolean
is_in (LrgCircuit *circuit,
       Item       *item)
{
	guint         *numbers[N_NUMBERS];
	LrgCircuitPart part;
	guint          k;

	(void) list_numbers (item, numbers);
	for (k = 0; k < N_NODES; k++)
		if (k < count_ports (item->is.kind) * N_CORES ? *numbers[k] == 0 || !lrg_circuit_has_node (circuit, *numbers[k]) : *numbers[k] != 0)
			return FALSE;
	for (; k < 2 * N_NODES; k++)
		if ((item->harm & (LRG_WIRING_HARM_CUT | LRG_WIRING_HARM_SHORT)) != 0 && (k - N_NODES) % N_CORES < item->is.cores ?
		    *numbers[k] == 0 || !lrg_circuit_has_node (circuit, *numbers[k]) : *numbers[k] != 0)
			return FALSE;
	for (; k < N_NUMBERS; k++)
		if (*numbers[k] != 0 && !lrg_circuit_get (circuit, *numbers[k], &part))
			return FALSE;
	return (item->main != 0) == (item->is.kind != LRG_WIRING_KIND_JUNCTION && item->is.kind != LRG_WIRING_KIND_CABLE);
}

static LrgWiringHeat
read_heat (LrgStateBuffer *buffer)
{
	LrgWiringHeat heat = { 0 };

	heat.made = lrg_state_buffer_read_double (buffer);
	heat.sparks = lrg_state_buffer_read_double (buffer);
	heat.burnt = lrg_state_buffer_read_double (buffer);
	heat.given = lrg_state_buffer_read_double (buffer);
	return heat;
}

static gboolean
lrg_wiring_load_state (LrgSimStateful  *stateful,
                       LrgStateBuffer  *buffer,
                       GError         **error)
{
	LrgWiring            *self = LRG_WIRING (stateful);
	const guint32         version = lrg_state_buffer_read_uint32 (buffer);
	const gdouble         ambient = lrg_state_buffer_read_double (buffer);
	const LrgWiringHeat   heat = read_heat (buffer);
	const guint32         n = lrg_state_buffer_read_uint32 (buffer);
	g_autoptr(GPtrArray)  items = g_ptr_array_new_with_free_func (item_free);
	g_autoptr(GHashTable) names = g_hash_table_new (g_str_hash, g_str_equal);
	g_autoptr(LrgCircuit) circuit = lrg_circuit_new ();
	g_autoptr(LrgControlNet) controls = lrg_control_net_new ();
	gboolean              sane;
	guint                 i;

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	sane = version == STATE_VERSION && is_from (ambient, 1.0, 5000.0) && isfinite (heat.made) && isfinite (heat.sparks) &&
	       isfinite (heat.burnt) && isfinite (heat.given) && n >= 1 && n <= MAX_PARTS + 1 && 4 * ((gsize) n - 1) <= lrg_state_buffer_get_remaining (buffer);
	if (sane)
		g_ptr_array_add (items, g_new0 (Item, 1));
	for (i = 1; sane && i < n; i++)
	{
		const guint32 it = lrg_state_buffer_read_uint32 (buffer);
		Item         *item = g_new0 (Item, 1);

		g_ptr_array_add (items, item);
		item->serial = it >> 1;
		sane = it >> 1 <= 0xffffu;
		if ((it & 1u) == 0)
			continue;
		sane = sane && read_item (buffer, item);
		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
		sane = sane && g_hash_table_insert (names, item->name, GUINT_TO_POINTER (i)) &&
		       (item->is.kind != LRG_WIRING_KIND_CABLE || know_cable (item, NULL));
	}
	if (sane && !lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (circuit), buffer, error))
		return FALSE;
	/* read apart first, as all or nothing is taken */
	if (sane && !lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (controls), buffer, error))
		return FALSE;
	for (i = 1; sane && i < n; i++)
		sane = ((Item *) g_ptr_array_index (items, i))->name == NULL || is_in (circuit, g_ptr_array_index (items, i));
	if (!sane)
	{
		g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_STATE, "The state of a wiring is damaged, or of version %u and not %u", version, STATE_VERSION);
		return FALSE;
	}
	/* the circuit and the net stay the same objects: others hold them.  What was read
	 * once is read again without fail. */
	{
		g_autoptr(LrgStateBuffer) again = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) read = NULL;
		g_autoptr(GBytes)         bytes = NULL;

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (circuit), again);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (controls), again);
		bytes = lrg_state_buffer_to_bytes (again);
		read = lrg_state_buffer_new_from_bytes (bytes);
		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->circuit), read, error) ||
		    !lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->controls), read, error))
			return FALSE;
	}
	g_hash_table_unref (self->names);
	g_ptr_array_unref (self->items);
	self->names = g_steal_pointer (&names);
	self->items = g_steal_pointer (&items);
	self->ambient = ambient;
	self->heat = heat;
	self->lowest = 1;
	self->loose = FALSE;
	self->changes++;
	return TRUE;
}

static void
lrg_wiring_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_wiring_get_state_id;
	iface->save_state = lrg_wiring_save_state;
	iface->load_state = lrg_wiring_load_state;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_wiring_finalize (GObject *object)
{
	LrgWiring *self = LRG_WIRING (object);

	(void) g_signal_handlers_disconnect_by_data (self->circuit, self);
	g_object_unref (self->circuit);
	/* others may hold it longer than this */
	lrg_control_net_set_meter_func (self->controls, NULL, NULL, NULL);
	g_object_unref (self->controls);
	g_hash_table_unref (self->names);
	g_ptr_array_unref (self->items);
	G_OBJECT_CLASS (lrg_wiring_parent_class)->finalize (object);
}

static void
lrg_wiring_class_init (LrgWiringClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_wiring_finalize;

	/**
	 * LrgWiring::opened:
	 * @self: the installation
	 * @id: the number of the part
	 * @name: what it is called
	 *
	 * A fuse has melted, a breaker or a residual-current device has opened, or a
	 * lamp has burnt out. Emitted after all of a step is done; anything may be
	 * changed in a handler.
	 *
	 * Since: 0.42
	 */
	signals[SIGNAL_OPENED] = g_signal_new ("opened", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT,
	                                       G_TYPE_STRING);

	/**
	 * LrgWiring::harmed:
	 * @self: the installation
	 * @id: the number of the cable
	 * @name: what it is called
	 * @harm: what is new of it
	 *
	 * Its own current was too much for a cable: its insulation has failed or
	 * begun to burn, or its conductors have melted. Not emitted for what
	 * lrg_wiring_harm() does. Emitted after all of a step is done.
	 *
	 * Since: 0.42
	 */
	signals[SIGNAL_HARMED] = g_signal_new ("harmed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3, G_TYPE_UINT,
	                                       G_TYPE_STRING, LRG_TYPE_WIRING_HARM);

	/**
	 * LrgWiring::spark:
	 * @self: the installation
	 * @id: the number of the part
	 * @name: what it is called
	 * @where: of a broken cable how far from its inlet, 0 to 1
	 * @joules: what was in it
	 *
	 * It has sparked: a switch opened or a plug was pulled while current went
	 * through, a cable was cut, or an arc burns between two conductors, which is
	 * told each step. Emitted after all of a step is done.
	 *
	 * Since: 0.42
	 */
	signals[SIGNAL_SPARK] = g_signal_new ("spark", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 4, G_TYPE_UINT,
	                                      G_TYPE_STRING, G_TYPE_DOUBLE, G_TYPE_DOUBLE);
}

static void
lrg_wiring_init (LrgWiring *self)
{
	self->circuit = lrg_circuit_new ();
	self->controls = lrg_control_net_new ();
	lrg_control_net_set_meter_func (self->controls, read_meter, self, NULL);
	self->items = g_ptr_array_new_with_free_func (item_free);
	g_ptr_array_add (self->items, g_new0 (Item, 1));
	self->names = g_hash_table_new (g_str_hash, g_str_equal);
	self->lowest = 1;
	self->ambient = ROOM;
	g_signal_connect (self->circuit, "opened", G_CALLBACK (on_opened), self);
}

LrgWiring *
lrg_wiring_new (void)
{
	return g_object_new (LRG_TYPE_WIRING, NULL);
}
