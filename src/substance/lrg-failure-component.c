/* lrg-failure-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <string.h>
#include <glib/gstdio.h>
#include <raylib.h>

#include "lrg-failure-component.h"
#include "lrg-failure-coupling-private.h"
#include "lrg-failure-skin-private.h"
#include "../physics/lrg-dynamics-private.h"
#include "../physics/lrg-fracture.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "lrg-failure-net-private.h"
#include "lrg-make-level-private.h"
#include "lrg-strike-level-private.h"
#include "lrg-failure-pieces-private.h"
#include "lrg-failure-settings-private.h"
#include "lrg-mass.h"
#include "lrg-substance-bridge.h"
#include "lrg-substance-parts.h"
#include "lrg-weight-component.h"
#include "lrg-weight-component-private.h"
#include "../air/lrg-air-report-private.h"
#include "../air/lrg-air-surface-component-private.h"
#include "../core/lrg-math3d.h"
#include "../destruction/lrg-destruction-world.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-physics-shape.h"
#include "../graphics/lrg-material.h"
#include "../graphics/lrg-gltf-geometry.h"
#include "../graphics/lrg-uv-unwrap.h"
#include "../scene/lrg-obj-writer.h"
#include "../lighting/lrg-trace-private.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-deformable-component.h"
#include "../world3d/components/lrg-destructible-component.h"
#include "../world3d/components/lrg-destructible-mesh-component.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-mesh-renderer-component-private.h"
#include "../world3d/components/lrg-particle-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"

#define DUST_LIFE (4.0)      /* s */

typedef struct
{
	LrgEntity3D *entity;     /* ref */
	gdouble      until;
} Dust;

/* What flies off a layer, in the frame of the hit. */
typedef struct
{
	LrgFailureMark mark;
	gdouble        point[3];
	gdouble        thick;
	gdouble        turn;         /* of the grain */
	gdouble        due;          /* by the clock of the component */
	gfloat         frame[16];
	gfloat         at[3];        /* in the world */
	gfloat         color[4];
	guint64        luck;
	LrgSubstance  *made;         /* nullable */
} Flight;

/* A body that hit the panel in the last step of the physics. */
typedef struct
{
	guint   body;
	LrgLoad load;
	gfloat  point[3];
	gfloat  way[3];
	gfloat  impulse;             /* N s the solver took from it */
	StrikeMeeting both;          /* with "striking": worked out for both together */
} Blow;

static void
blow_clear (gpointer data)
{
	_lrg_strike_meeting_clear (&((Blow *) data)->both);
}

/* A mesh that is made beside the game: a panel full of holes takes a tenth of a second. */
typedef struct
{
	gint          ref_count;
	GMutex        lock;
	GCond         ready;
	FailurePlan  *plan;
	guint         sides[3];      /* of the entity, for those of the sheet */
	gfloat        scale[3];
	guint         version;       /* of the sheet */
	LrgMeshData  *mesh;          /* NULL until it is ready */
} Job;

struct _LrgFailureComponent
{
	LrgComponent         parent_instance;
	gchar               *made_of;         /* nullable: a name */
	gchar               *known_as;        /* what @made was looked up for */
	LrgSubstance        *made;            /* nullable, ref */
	gchar               *numbers;
	GHashTable          *table;           /* of @numbers: name -> gdouble */
	LrgSubstanceAskFunc  ask;             /* nullable */
	gpointer             substance;
	GDestroyNotify       destroy;
	gboolean             held;
	gboolean             backed;
	gdouble              wall;            /* m of what has nothing in it */
	gdouble              grain;           /* degrees */
	gdouble              detail;
	guint                max_pieces;
	LrgFailureSettings  *own;             /* its switches */
	LrgFailureSettings  *rules;           /* with those of level and project; nullable */
	guint64              luck;            /* of pieces, where nothing is kept that counts */
	gchar               *inside_color;
	gchar               *crack_color;

	LrgFailureSheet     *sheet;
	GArray              *coats;           /* FailureCoat: its layers; the sheet asks them */
	LrgMeshData         *original;        /* the mesh it had, nullable */
	FailureSkin         *skin;            /* with the scars that are drawn, nullable */
	GPtrArray           *memos;           /* FailureMemo for each layer, from the last mesh */
	guint                skin_epoch;
	gdouble              taken;           /* kg that are gone from its weight */
	gfloat               struck[3];       /* where, in metres of its own frame */
	guint                shown;           /* the version of the sheet that is drawn, or being made */
	guint                known;           /* the version bodies and the air know */
	guint                n_wide;          /* holes that bodies know */
	Job                 *job;             /* nullable */
	gboolean             waits;
	guint                axis;            /* the thin one */
	gboolean             is_mesh;         /* no panel: any other shape */
	gfloat               scale[3];
	guint                bound;           /* its own body in the physics */
	gboolean             has_slots;
	gboolean             arrived;         /* the net knows that it can have scars */
	guint                slots_from;      /* and which of the renderer those are */
	guint                slots_to;
	gchar               *barren;          /* the file, as it was, that no mesh came out of; nullable */
	LrgComponent        *covered;         /* the renderer that shows the sheet, not owned */
	LrgCollider3DKind    kind;            /* what its collider was */
	gboolean             changed_collider;
	LrgAirMaterial      *air;             /* ref: what the air knew of it before */
	FailurePieces       *pieces;
	GQueue               clouds;          /* Dust */
	LrgDynamicsWorld    *dynamics;        /* ref, nullable: whose contacts it hears */
	gulong               hears;
	GArray              *blows;           /* Blow */
	gboolean             unfolds;
	gboolean             folding;         /* what is drawn is not the end of it */
	GArray              *births;          /* gdouble: when each scar was made, by its number */
	GArray              *flights;         /* Flight, refs: what comes out behind a little later */
	gdouble              clock;           /* s that steps told it of, whatever their length */
	gfloat               carried[3];      /* m/s its pieces have besides */
	MakeSwitch           striking;        /* the part of LrgSubstanceParts */
	gboolean             hollow;          /* its layers are a shell round nothing */
	gboolean             burst;           /* into chunks, in this step */
	gboolean             shared;          /* it broke by a blow that was worked out for both */
	gboolean             watches;         /* how fast things come at it, in @dynamics */
	LrgMaterial         *inside;          /* ref, nullable */
};

G_DEFINE_FINAL_TYPE (LrgFailureComponent, lrg_failure_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_SETTINGS,                        /* and the nine that follow */
	PROP_MADE_OF = PROP_SETTINGS + N_FAILURE_SETTINGS_PROPS,
	PROP_NUMBERS,
	PROP_HELD,
	PROP_BACKED,
	PROP_WALL,
	PROP_GRAIN,
	PROP_DETAIL,
	PROP_MAX_PIECES,
	PROP_INSIDE_COLOR,
	PROP_CRACK_COLOR,
	PROP_WAITS,
	PROP_UNFOLDS,
	PROP_INSIDE_MATERIAL,
	N_PROPS
};

enum
{
	SIGNAL_STRUCK,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

/* ==========================================================================
 * Numbers
 * ========================================================================== */

static GHashTable *
read_numbers (const gchar *text)
{
	GHashTable     *table = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
	g_auto(GStrv)   words = NULL;
	g_autofree gchar *plain = g_strdelimit (g_strdup (text != NULL ? text : ""), ",;:=\n\t", ' ');
	const gchar    *name = NULL;
	guint           i;

	words = g_strsplit (plain, " ", -1);
	for (i = 0; words[i] != NULL; i++)
	{
		gchar  *end = NULL;
		gdouble value;

		if (*words[i] == '\0')
			continue;
		if (name == NULL)
		{
			name = words[i];
			continue;
		}
		value = g_ascii_strtod (words[i], &end);
		if (end == words[i] || *end != '\0' || !isfinite (value))
			g_warning ("LrgFailureComponent: \"%s\" is no number for %s", words[i], name);
		else
			g_hash_table_insert (table, g_strdup (name), g_memdup2 (&value, sizeof value));
		name = NULL;
	}
	if (name != NULL)
		g_warning ("LrgFailureComponent: %s has no number", name);
	return table;
}

/* the sheet asks the component, so that what it is made of may change */
static gdouble
ask_component (gpointer     substance,
               const gchar *property,
               gdouble      temperature,
               gdouble      wetness,
               gdouble      rate)
{
	LrgFailureComponent *self = substance;
	const gdouble       *value;

	if (self->ask != NULL)
		return self->ask (self->substance, property, temperature, wetness, rate);
	value = self->table != NULL ? g_hash_table_lookup (self->table, property) : NULL;
	if (value != NULL)
		return *value;
	return self->made != NULL ? lrg_substance_ask (self->made, property, temperature, wetness, rate) : NAN;
}

/* what is switched on for it, by its own word, that of the level and that of the
 * project; %NULL-safe for all who ask */
static LrgFailureSettings *
rules_of (LrgFailureComponent *self)
{
	LrgFailureSettings *now = _lrg_failure_settings_find (lrg_component_get_entity (LRG_COMPONENT (self)), self->own, self->rules);

	if (now != self->rules)
	{
		g_set_object (&self->rules, now);
		if (self->sheet != NULL)
			lrg_failure_sheet_set_settings (self->sheet, self->rules);
	}
	g_object_unref (now);
	return self->rules;
}

gboolean
_lrg_failure_component_get_ask (LrgFailureComponent *self,
                                LrgSubstanceAskFunc *out_ask,
                                gpointer            *out_substance)
{
	if (self->ask == NULL && self->made == NULL && (self->table == NULL || g_hash_table_size (self->table) == 0))
		return FALSE;
	/* a material of the library says more of itself, as how it rubs */
	if (self->ask == NULL && (self->table == NULL || g_hash_table_size (self->table) == 0))
	{
		*out_ask = (LrgSubstanceAskFunc) lrg_substance_ask;
		*out_substance = self->made;
		return TRUE;
	}
	*out_ask = ask_component;
	*out_substance = self;
	return TRUE;
}

void
_lrg_failure_component_set_carried (LrgFailureComponent *self,
                                    const gfloat        *velocity)
{
	memcpy (self->carried, velocity, sizeof self->carried);
}

LrgFailureSettings *
_lrg_failure_component_get_rules (LrgFailureComponent *self)
{
	return rules_of (self);
}

LrgFailureSettings *
lrg_failure_component_get_settings (LrgFailureComponent *self)
{
	g_return_val_if_fail (LRG_IS_FAILURE_COMPONENT (self), NULL);
	return rules_of (self);
}

static gboolean
is_on (LrgFailureComponent *self,
       LrgFailurePart       part)
{
	return lrg_failure_settings_is_on (self->rules, part);
}

/* what it is made of and has been through, now */
static void
look_up (LrgFailureComponent *self)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	FailureState  state;

	/* of several layers each knows its own; they are looked up when it joins */
	if (self->coats->len < 2)
	{
		LrgSubstance *made = _lrg_failure_coupling_find (entity, self->made_of, &self->known_as, self->made);

		g_set_object (&self->made, made);
	}
	if (self->sheet == NULL)
		return;
	_lrg_failure_coupling_read (entity, &state);
	lrg_failure_sheet_set_state (self->sheet, state.lost, state.temperature, state.wetness);
}

LrgSubstance *
_lrg_failure_component_get_substance (LrgFailureComponent *self)
{
	return self->ask == NULL ? self->made : NULL;
}

/* "#rrggbb" or "#rrggbbaa" */
static gboolean
read_color (const gchar *text,
            gfloat      *out)
{
	guint n[4] = { 0, 0, 0, 255 };
	guint i;

	if (text == NULL || text[0] != '#' || (strlen (text) != 7 && strlen (text) != 9))
		return FALSE;
	for (i = 0; 2u * i + 1u < strlen (text); i++)
	{
		const gint high = g_ascii_xdigit_value (text[2u * i + 1u]);
		const gint low = g_ascii_xdigit_value (text[2u * i + 2u]);

		if (high < 0 || low < 0)
			return FALSE;
		n[i] = (guint) (16 * high + low);
	}
	for (i = 0; i < 4; i++)
		out[i] = (gfloat) n[i] / 255.0f;
	return TRUE;
}

/* ==========================================================================
 * Frames
 * ========================================================================== */

/* which axis of the entity is the @i-th of the sheet; a mesh has those it has */
static guint
side_of (LrgFailureComponent *self,
         guint                i)
{
	return self->is_mesh ? i : (self->axis + 1u + i) % 3u;
}

/* The frame of the sheet in the world: x and y are the two broad axes of the cube, z
 * the thin one, none with a scale. */
static void
sheet_matrix (LrgFailureComponent *self,
              gfloat              *out)
{
	const gfloat *m = lrg_entity3d_peek_world_matrix (lrg_component_get_entity (LRG_COMPONENT (self)));
	guint         i;
	guint         k;

	lrg_math3d_identity (out);
	for (i = 0; i < 3; i++)
	{
		const guint  from = side_of (self, i);
		const gfloat length = sqrtf (m[4 * from] * m[4 * from] + m[4 * from + 1] * m[4 * from + 1] + m[4 * from + 2] * m[4 * from + 2]);

		for (k = 0; k < 3; k++)
			out[4 * i + k] = length > 0.0f ? m[4 * from + k] / length : 0.0f;
	}
	memcpy (out + 12, m + 12, 3 * sizeof (gfloat));
}

/* a mesh of the sheet in the frame of the entity, whose scale comes on top again */
static void
to_entity (const guint  *sides,
           const gfloat *scale,
           LrgMeshData  *mesh)
{
	gfloat *p = lrg_mesh_data_edit_positions (mesh);
	gfloat *n = lrg_mesh_data_edit_normals (mesh);
	const guint count = lrg_mesh_data_get_n_vertices (mesh);
	guint   i;
	guint   k;

	for (i = 0; i < count; i++)
	{
		gfloat at[3];
		gfloat up[3];
		gfloat length = 0.0f;

		for (k = 0; k < 3; k++)
		{
			const guint to = sides[k];

			at[to] = p[3u * i + k] / scale[to];
			up[to] = n != NULL ? n[3u * i + k] * scale[to] : 0.0f;
		}
		for (k = 0; k < 3; k++)
			length += up[k] * up[k];
		length = sqrtf (length);
		for (k = 0; k < 3; k++)
		{
			p[3u * i + k] = at[k];
			if (n != NULL && length > 0.0f)
				n[3u * i + k] = up[k] / length;
		}
	}
}

/* ==========================================================================
 * What flies off
 * ========================================================================== */

static LrgMeshRendererComponent *
renderer_of (LrgFailureComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));

	return entity != NULL ? (LrgMeshRendererComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;
}

static void
inside_look (LrgFailureComponent *self,
             LrgSubstance        *made,
             gfloat              *color)
{
	LrgMeshRendererComponent *looks = renderer_of (self);
	guint                     k;

	color[0] = color[1] = color[2] = 0.7f;
	color[3] = 1.0f;
	if (looks != NULL)
		lrg_mesh_renderer_component_get_color (looks, color);
	if (read_color (self->inside_color, color))
		return;
	if (made != NULL && lrg_substance_get_color (made, lrg_substance_property_find ("color"), color))
		return;
	/* fresh breaks are lighter than what has seen the weather */
	for (k = 0; k < 3; k++)
		color[k] = color[k] + 0.25f * (1.0f - color[k]);
}

/* m that dust has before it, from @at along @way: what stands there keeps it back */
static gdouble
room_before (LrgFailureComponent *self,
             LrgWorld3D          *world,
             const gfloat        *at,
             const gfloat        *way)
{
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (world);
	LrgRayHit         hit;
	gfloat            from[3];
	guint             k;

	if (physics == NULL)
		return 2.0;
	for (k = 0; k < 3; k++)
		from[k] = at[k] + 0.001f * way[k];
	return lrg_dynamics_world_raycast (physics, from, way, 2.0f, G_MAXUINT32, self->bound, &hit) ? hit.fraction : 2.0;
}

static void
puff (LrgFailureComponent *self,
      LrgWorld3D          *world,
      LrgSubstance        *made,
      const gfloat        *at,
      const gfloat        *way,
      gdouble              mass,
      gdouble              speed,
      gdouble              wide)
{
	/* A gram of dust is a cloud of a hand, 20 g one of half a metre.  It comes out as a jet
	 * that the air stops within a metre, opens and thins, and what is left of it drifts. */
	const gdouble                   room = room_before (self, world, at, way);
	/* what has little room fills it and comes to rest there: drag stops a jet after a
	 * ninth of the way it would go in a second, and a billow is some half of @size */
	const gdouble                   size = MIN (CLAMP (0.35 * cbrt (mass / 0.02), 0.03, 0.8), room);
	const gdouble                   fast = MIN (CLAMP (1.2 * speed, 2.0, 16.0) * sqrt (CLAMP (size / 0.3, 0.2, 1.5)), 9.0 * 0.5 * room);
	const guint                     n = (guint) CLAMP (170.0 * size / 0.3, 40.0, 260.0);
	gfloat                          color[4];
	gchar                           words[12][G_ASCII_DTOSTR_BUF_SIZE];
	g_autoptr(GString)              text = NULL;
	g_autoptr(LrgParticleAsset)     asset = NULL;
	g_autoptr(LrgParticleComponent) cloud = NULL;
	Dust                           *dust;
	guint                           i;

	mass *= _lrg_failure_settings_dust_amount (self->rules);
	if (!is_on (self, LRG_FAILURE_PART_DUST) || !(mass > 1e-5) || room < 0.01)
		return;
	while (self->clouds.length >= 12)
	{
		dust = g_queue_pop_head (&self->clouds);
		if (lrg_entity3d_get_world (dust->entity) == world)
			(void) lrg_world3d_remove_entity (world, dust->entity);
		g_object_unref (dust->entity);
		g_free (dust);
	}
	if (self->inside_color != NULL || made == NULL || !lrg_substance_get_color (made, lrg_substance_property_find ("dust-color"), color))
		inside_look (self, made, color);
#define RGB (guint) (255.0f * color[0]), (guint) (255.0f * color[1]), (guint) (255.0f * color[2])
#define NUMBER(i, x) g_ascii_formatd (words[i], sizeof words[i], "%.4f", (x))
	(void) NUMBER (0, CLAMP (0.4 * wide, 0.002, 0.2));
	(void) NUMBER (1, 0.04 * fast);
	(void) NUMBER (2, fast);
	for (i = 0; i < 3; i++)
		(void) NUMBER (3 + i, way[i]);
	(void) NUMBER (6, 0.06 * size);
	(void) NUMBER (7, 0.26 * size);
	text = g_string_new (NULL);
	g_string_append_printf (text, "version: 1\nname: Dust\nseed: %u\nloop: false\nduration: %d\nemitters:\n",
	                        (guint) (self->sheet != NULL ? lrg_failure_sheet_get_version (self->sheet) : 1u), (gint) DUST_LIFE);
	/* billows: some of it in the light, some in the shade of the rest */
	for (i = 0; i < 3; i++)
	{
		static const gfloat shades[3] = { 0.66f, 0.94f, 1.22f };
		guint               c[3];
		guint               k;

		for (k = 0; k < 3; k++)
			c[k] = (guint) (255.0f * CLAMP (color[k] * shades[i], 0.0f, 1.0f));
#define SHADE c[0], c[1], c[2]
		g_string_append_printf (text, "- name: jet %u\n  max-particles: 100\n  renderer: {kind: billboard, blend: alpha}\n  modules:\n"
		                        "  - {type: burst, count: %u}\n  - {type: shape, shape: sphere, radius: %s}\n"
		                        "  - {type: velocity, speed: [%s, %s], direction: [%s, %s, %s], spread: 17}\n"
		                        "  - {type: lifetime, lifetime: [0.25, 1.3]}\n  - {type: size, size: [%s, %s]}\n"
		                        "  - {type: rotation, rotation: [0, 360]}\n  - {type: drag, drag: 9}\n  - {type: gravity, gravity: [0, -0.5, 0]}\n"
		                        "  - {type: size-over-life, curve: '0 0.12; 0.1 0.45; 0.4 1; 1 1.7'}\n"
		                        "  - {type: color-over-life, gradient: '0 #%02x%02x%02x00; 0.02 #%02x%02x%02x30; 0.12 #%02x%02x%02x28; 0.5 #%02x%02x%02x10; 1 #%02x%02x%02x00'}\n",
		                        i + 1u, n / 3u, words[0], words[1], words[2], words[3], words[4], words[5], words[6], words[7], SHADE, SHADE, SHADE, SHADE, SHADE);
#undef SHADE
	}
	g_string_append_printf (text, "- name: haze\n  max-particles: 120\n  renderer: {kind: billboard, blend: alpha}\n  modules:\n"
	                        "  - {type: burst, count: %u}\n  - {type: shape, shape: sphere, radius: %s}\n"
	                        "  - {type: velocity, speed: [0.1, %s], direction: [%s, %s, %s], spread: 48}\n"
	                        "  - {type: lifetime, lifetime: [1.2, 3.8]}\n  - {type: size, size: [%s, %s]}\n"
	                        "  - {type: rotation, rotation: [0, 360]}\n  - {type: drag, drag: 4}\n  - {type: gravity, gravity: [0.05, -0.12, 0]}\n"
	                        "  - {type: size-over-life, curve: '0 0.15; 0.25 1; 1 2.6'}\n"
	                        "  - {type: color-over-life, gradient: '0 #%02x%02x%02x04; 0.3 #%02x%02x%02x10; 1 #%02x%02x%02x00'}\n",
	                        n / 4u, NUMBER (8, CLAMP (0.7 * wide, 0.003, 0.4)), NUMBER (9, 0.12 * fast), words[3], words[4], words[5],
	                        NUMBER (10, 0.2 * size), NUMBER (11, 0.5 * size), RGB, RGB, RGB);
#undef NUMBER
#undef RGB
	asset = lrg_particle_asset_new_from_data (text->str, (gssize) text->len, NULL, NULL);
	if (asset == NULL)
		return;
	cloud = lrg_particle_component_new_with_asset (asset);
	dust = g_new0 (Dust, 1);
	dust->entity = lrg_entity3d_new_with_name ("Dust");
	dust->until = lrg_world3d_get_fixed_time (world) + DUST_LIFE;
	lrg_entity3d_set_position (dust->entity, at);
	lrg_entity3d_add_component (dust->entity, LRG_COMPONENT (cloud));
	lrg_world3d_add_entity (world, dust->entity);
	g_queue_push_tail (&self->clouds, dust);
}

/* a polygon on one side of a line: a x + b y <= c */
static guint
cut (const gdouble *in,
     guint          n,
     gdouble        a,
     gdouble        b,
     gdouble        c,
     gdouble       *out)
{
	guint made = 0;
	guint i;

	for (i = 0; i < n; i++)
	{
		const gdouble *p = in + 2u * i;
		const gdouble *q = in + 2u * ((i + 1u) % n);
		const gdouble  dp = a * p[0] + b * p[1] - c;
		const gdouble  dq = a * q[0] + b * q[1] - c;

		if (dp <= 0.0)
		{
			out[2u * made] = p[0];
			out[2u * made + 1u] = p[1];
			made++;
		}
		if ((dp <= 0.0) != (dq <= 0.0))
		{
			const gdouble t = dp / (dp - dq);

			out[2u * made] = p[0] + t * (q[0] - p[0]);
			out[2u * made + 1u] = p[1] + t * (q[1] - p[1]);
			made++;
		}
	}
	return made;
}

static void
throw_piece (LrgFailureComponent *self,
             LrgWorld3D          *world,
             const LrgMeshData   *mesh,
             GObject             *material,
             const gfloat        *color,
             const gfloat        *frame,
             const gdouble       *local,
             const gdouble       *velocity,
             const gfloat        *size,
             gdouble              mass,
             gdouble              spin,
             const gchar         *name,
             guint64             *luck)
{
	gfloat matrix[16];
	gfloat v[3];
	gfloat w[3];
	guint  k;

	memcpy (matrix, frame, sizeof matrix);
	for (k = 0; k < 3; k++)
	{
		matrix[12 + k] = (gfloat) (frame[12 + k] + frame[k] * local[0] + frame[4 + k] * local[1] + frame[8 + k] * local[2]);
		v[k] = (gfloat) (frame[k] * velocity[0] + frame[4 + k] * velocity[1] + frame[8 + k] * velocity[2]);
		w[k] = (gfloat) (spin * (2.0 * failure_unit (luck) - 1.0));
		if (self->carried[k] != 0.0f)
			v[k] += self->carried[k];
	}
	if (!is_on (self, LRG_FAILURE_PART_SPLINTERS))
		return;
	_lrg_failure_pieces_set_made (self->pieces, _lrg_failure_component_get_substance (self));
	_lrg_failure_pieces_add (self->pieces, world, mesh, material, color, matrix, size, mass, v, w, name, self->max_pieces);
}

typedef struct
{
	LrgMeshData *mesh;
	gdouble      middle[2];
	gfloat       size[3];
	gdouble      mass;
	gdouble      speed;          /* how fast beside the others, along the blow */
} Shard;

/* All of a panel in shards: sectors between the cracks, broken across, or crumbs. */
static void
fall_apart (LrgFailureComponent  *self,
            LrgWorld3D           *world,
            LrgFailureSheet      *sheet,
            LrgSubstance         *made,
            const LrgFailureMark *mark,
            const gdouble        *at,
            const gfloat         *frame,
            guint64              *luck)
{
	const gdouble             density = CLAMP (made != NULL && made != self->made ? lrg_substance_ask (made, "density", 293.15, 0.0, 0.0) : ask_component (self, "density", 293.15, 0.0, 0.0), 1.0, 1e5);
	LrgMeshRendererComponent *looks = renderer_of (self);
	GObject                  *material = looks != NULL ? lrg_mesh_renderer_component_get_material (looks) : NULL;
	gfloat                    color[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	const gdouble             toward = at[2] > 0.0 ? -1.0 : 1.0;
	gdouble                   width;
	gdouble                   height;
	gdouble                   thick;
	guint                     sectors;
	guint                     rings;
	guint                     s;
	guint                     r;
	g_autofree gdouble       *turns = NULL;
	gdouble                   edges[9];
	g_autoptr(GArray)         shards = g_array_new (FALSE, TRUE, sizeof (Shard));
	gdouble                   energy = 0.0;
	gdouble                   mass = 0.0;
	gdouble                   scale;
	const gboolean            crumbs = mark->fragment_size > 0.0 && mark->fragment_size < 0.03;

	lrg_failure_sheet_get_size (sheet, &width, &height, &thick);
	if (looks != NULL)
		lrg_mesh_renderer_component_get_color (looks, color);
	/* a layer that is not in front looks like what it is made of */
	if (made != NULL && made != self->made)
	{
		material = NULL;
		inside_look (self, made, color);
	}
	if (crumbs)
	{
		/* it falls in lumps of crumbs that still hang together, as many as may be */
		const gdouble size = MAX (sqrt (width * height / MAX (self->max_pieces, 1u)) * 1.02, mark->fragment_size);
		const guint   nx = (guint) CLAMP (ceil (width / size), 1.0, 200.0);
		const guint   ny = (guint) CLAMP (ceil (height / size), 1.0, 200.0);

		sectors = nx;
		rings = ny;
	}
	else
	{
		sectors = CLAMP (mark->cracks, 3u, 24u);
		rings = 4;
		turns = g_new (gdouble, sectors + 1u);
		for (s = 0; s < sectors; s++)
			turns[s] = 2.0 * G_PI * (s + 0.6 * (failure_unit (luck) - 0.5)) / sectors;
		turns[sectors] = turns[0] + 2.0 * G_PI;
		edges[0] = 0.0;
		edges[1] = 0.12 * MIN (width, height);
		edges[2] = 0.3 * MIN (width, height);
		edges[3] = 0.6 * MIN (width, height);
		edges[4] = 4.0 * (width + height);
	}
	for (r = 0; r < rings; r++)
		for (s = 0; s < sectors; s++)
		{
			gdouble                one[2 * 16];
			gdouble                two[2 * 16];
			gdouble                area = 0.0;
			gdouble                away;
			guint                  n = 0;
			guint                  k;
			Shard                  shard;

			if (crumbs)
			{
				/* corners that move the same for all who share them */
				for (k = 0; k < 4; k++)
				{
					const guint cx = s + (k == 1 || k == 2 ? 1u : 0u);
					const guint cy = r + (k >= 2 ? 1u : 0u);
					guint64     own = *luck ^ (((guint64) cy << 20) | cx);

					one[2u * n] = ((gdouble) cx / sectors - 0.5 + (cx == 0 || cx == sectors ? 0.0 : 0.5 * (failure_unit (&own) - 0.5) / sectors)) * width;
					one[2u * n + 1u] = ((gdouble) cy / rings - 0.5 + (cy == 0 || cy == rings ? 0.0 : 0.5 * (failure_unit (&own) - 0.5) / rings)) * height;
					n++;
				}
			}
			else
			{
				const gdouble from = edges[r];
				const gdouble to = edges[r + 1u];

				if (from > 0.0)
				{
					one[0] = at[0] + from * cos (turns[s + 1u]);
					one[1] = at[1] + from * sin (turns[s + 1u]);
					one[2] = at[0] + from * cos (turns[s]);
					one[3] = at[1] + from * sin (turns[s]);
					n = 2;
				}
				else
				{
					one[0] = at[0];
					one[1] = at[1];
					n = 1;
				}
				one[2u * n] = at[0] + to * cos (turns[s]);
				one[2u * n + 1u] = at[1] + to * sin (turns[s]);
				n++;
				one[2u * n] = at[0] + to * cos (turns[s + 1u]);
				one[2u * n + 1u] = at[1] + to * sin (turns[s + 1u]);
				n++;
				n = cut (one, n, 1.0, 0.0, 0.5 * width, two);
				n = cut (two, n, -1.0, 0.0, 0.5 * width, one);
				n = cut (one, n, 0.0, 1.0, 0.5 * height, two);
				n = cut (two, n, 0.0, -1.0, 0.5 * height, one);
			}
			if (n < 3)
				continue;
			memset (&shard, 0, sizeof shard);
			shard.mesh = _lrg_failure_pieces_make_prism (one, n, thick, shard.middle, &area);
			if (shard.mesh == NULL)
				continue;
			{
				gdouble low[2] = { G_MAXDOUBLE, G_MAXDOUBLE };
				gdouble high[2] = { -G_MAXDOUBLE, -G_MAXDOUBLE };

				for (k = 0; k < n; k++)
				{
					low[0] = MIN (low[0], one[2u * k]);
					low[1] = MIN (low[1], one[2u * k + 1u]);
					high[0] = MAX (high[0], one[2u * k]);
					high[1] = MAX (high[1], one[2u * k + 1u]);
				}
				shard.size[0] = (gfloat) (high[0] - low[0]);
				shard.size[1] = (gfloat) (high[1] - low[1]);
				shard.size[2] = (gfloat) thick;
			}
			shard.mass = density * area * thick;
			away = hypot (shard.middle[0] - at[0], shard.middle[1] - at[1]);
			if (mark->opening > 0.0)
				/* a pressure pushes all of it */
				shard.speed = 1.0;
			else if (mark->limit > 0.0)
				/* a bullet takes along what is near, the rest only falls */
				shard.speed = exp (-away / MAX (4.0 * mark->exit_radius, 0.12 * MIN (width, height)));
			else
				/* what is blunt pushes the tips, and the shards swing at the edge */
				shard.speed = MAX (1.0 - away / (0.5 * MIN (width, height)), 0.0);
			shard.speed *= 0.85 + 0.3 * failure_unit (luck);
			mass += shard.mass;
			energy += shard.mass * shard.speed * shard.speed;
			g_array_append_val (shards, shard);
		}
	/* together they have what the mark says */
	scale = energy > 0.0 ? toward * mark->back_speed * sqrt (mass / energy) : 0.0;
	for (s = 0; s < shards->len; s++)
	{
		const Shard  *shard = &g_array_index (shards, Shard, s);
		const gdouble away = MAX (hypot (shard->middle[0] - at[0], shard->middle[1] - at[1]), 1e-6);
		const gdouble local[3] = { shard->middle[0], shard->middle[1], 0.0 };
		gdouble       v[3];

		v[2] = scale * shard->speed;
		v[0] = 0.25 * fabs (v[2]) * (shard->middle[0] - at[0]) / away;
		v[1] = 0.25 * fabs (v[2]) * (shard->middle[1] - at[1]) / away;
		/* no two fall alike */
		v[2] = 0.97 * v[2] + 0.15 * (failure_unit (luck) - 0.5);
		throw_piece (self, world, shard->mesh, material, color, frame, local, v, shard->size, shard->mass, 2.0, "Shard", luck);
		lrg_mesh_data_free (shard->mesh);
	}
}

#define LUMP_AROUND 32u
#define LUMP_RINGS  7u

/* A bullet that did not get through and is not stuck: a lump of lead with a flat face
 * drops from where it hit. */
static void
drop_bullet (LrgFailureComponent  *self,
             LrgWorld3D           *world,
             const LrgFailureMark *mark,
             const gdouble        *point,
             const gdouble        *way,
             const gfloat         *frame,
             guint64              *luck)
{
	const gfloat           lead[4] = { 0.36f, 0.35f, 0.35f, 1.0f };
	const gdouble          side = point[2] > 0.0 ? 1.0 : -1.0;
	const gdouble          into = MIN (fabs (way[2]), 1.0);
	const gdouble          long_as = MAX (mark->length_out, 1e-4);
	const gfloat           size[3] = { (gfloat) mark->diameter_out, (gfloat) mark->diameter_out, (gfloat) long_as };
	gdouble                lobes[3];
	gdouble                local[3];
	gdouble                v[3];
	g_autoptr(LrgMeshData) mesh = NULL;
	guint                  i;
	guint                  k;

	if (!(mark->mass_out > 0.0) || !(mark->diameter_out > 1e-3) || !(mark->diameter_out < 0.1))
		return;
	/* wide and ragged where it met the panel, narrow at its base */
	for (i = 0; i < G_N_ELEMENTS (lobes); i++)
		lobes[i] = 2.0 * G_PI * failure_unit (luck);
	mesh = lrg_mesh_data_new ();
	for (i = 0; i <= LUMP_RINGS; i++)
	{
		const gdouble t = i == 0 ? 0.0 : (gdouble) (i - 1u) / (LUMP_RINGS - 2u);
		const gdouble up = i == LUMP_RINGS ? 1.0 : t;
		const gdouble wide = i == 0 || i == LUMP_RINGS ? 0.0 : 1.0 - 0.36 * pow (t, 0.6);

		for (k = 0; k <= LUMP_AROUND; k++)
		{
			const gdouble a = side * 2.0 * G_PI * k / LUMP_AROUND;
			const gdouble ragged = 0.94 + (1.0 - t) * (0.05 * sin (2.0 * a + lobes[0]) + 0.04 * sin (5.0 * a + lobes[1]) + 0.025 * sin (9.0 * a + lobes[2]));
			const gdouble r = 0.5 * mark->diameter_out * wide * ragged;

			(void) lrg_mesh_data_add_vertex (mesh, (gfloat) (r * cos (a)), (gfloat) (r * sin (a)), (gfloat) (side * long_as * (up - 0.5)));
		}
	}
	for (i = 0; i < LUMP_RINGS; i++)
		for (k = 0; k < LUMP_AROUND; k++)
		{
			const guint a = i * (LUMP_AROUND + 1u) + k;

			lrg_mesh_data_add_triangle (mesh, a, a + 1u, a + LUMP_AROUND + 1u);
			lrg_mesh_data_add_triangle (mesh, a + 1u, a + LUMP_AROUND + 2u, a + LUMP_AROUND + 1u);
		}
	lrg_mesh_data_compute_normals (mesh, 40.0f);
	/* what went along the panel goes on along it, the rest comes back from it */
	{
		const gdouble along = sqrt (MAX (1.0 - into * into, 0.0));
		const gdouble back = mark->speed_out * MAX (sin (MAX (mark->turn - 0.5 * G_PI, 0.0) + (along > 0.0 ? asin (along) : 0.0)), 0.0);
		const gdouble on = sqrt (MAX (mark->speed_out * mark->speed_out - back * back, 0.0)) / MAX (along, 1e-9);

		v[0] = along > 1e-6 ? on * way[0] : 0.0;
		v[1] = along > 1e-6 ? on * way[1] : 0.0;
		v[2] = side * back;
	}
	local[0] = point[0];
	local[1] = point[1];
	local[2] = point[2] + side * (0.5 * long_as + 2e-3);
	throw_piece (self, world, mesh, NULL, lead, frame, local, v, size, mark->mass_out, 12.0, "Bullet", luck);
}

/* Something of any other shape in shards: pieces of its skin, all over it. */
static void
fly_apart (LrgFailureComponent  *self,
           LrgWorld3D           *world,
           const LrgFailureMark *mark,
           gdouble               thick,
           const gdouble        *at,
           guint64              *luck)
{
	const LrgMeshData        *base = _lrg_failure_sheet_get_base (self->sheet);
	LrgMeshRendererComponent *looks = renderer_of (self);
	GObject                  *material = looks != NULL ? lrg_mesh_renderer_component_get_material (looks) : NULL;
	const gdouble             density = CLAMP (ask_component (self, "density", 293.15, 0.0, 0.0), 1.0, 1e5);
	const guint               n = CLAMP (self->max_pieces, 1u, 200u);
	gsize                     n_floats = 0;
	gsize                     n_indices = 0;
	const gfloat             *p = lrg_mesh_data_get_positions (base, &n_floats);
	const guint32            *t = lrg_mesh_data_get_indices (base, &n_indices);
	const guint               n_triangles = (guint) (n_indices / 3u);
	g_autofree gdouble       *sums = g_new0 (gdouble, n_triangles + 1u);
	gfloat                    color[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	gfloat                    entity[16];
	guint                     i;
	guint                     k;

	if (looks != NULL)
		lrg_mesh_renderer_component_get_color (looks, color);
	sheet_matrix (self, entity);
	for (i = 0; i < n_triangles; i++)
	{
		const gfloat *a = p + 3u * t[3u * i];
		const gfloat *b = p + 3u * t[3u * i + 1u];
		const gfloat *c = p + 3u * t[3u * i + 2u];
		const gdouble e[3] = { (gdouble) b[0] - a[0], (gdouble) b[1] - a[1], (gdouble) b[2] - a[2] };
		const gdouble f[3] = { (gdouble) c[0] - a[0], (gdouble) c[1] - a[1], (gdouble) c[2] - a[2] };
		const gdouble m[3] = { e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0] };

		sums[i + 1u] = sums[i] + 0.5 * sqrt (m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
	}
	if (!(sums[n_triangles] > 1e-8))
		return;
	for (i = 0; i < n; i++)
	{
		/* spread evenly over its skin */
		const gdouble          want = (i + failure_unit (luck)) / n * sums[n_triangles];
		const gdouble          area = sums[n_triangles] / n;
		const gdouble          r = sqrt (area / G_PI) * 1.25;
		guint                  low = 0;
		guint                  high = n_triangles;
		const gfloat          *a;
		const gfloat          *b;
		const gfloat          *c;
		gdouble                u = failure_unit (luck);
		gdouble                v = failure_unit (luck);
		gdouble                normal[3];
		gdouble                along[3];
		gdouble                place[3];
		gdouble                length;
		gfloat                 local[16];
		gfloat                 frame[16];
		gdouble                corners[2 * 6];
		gdouble                middle[2];
		gdouble                own = 0.0;
		gfloat                 size[3];
		const gdouble          zero[3] = { 0.0, 0.0, 0.0 };
		gdouble                push[3];
		gdouble                away = 0.0;
		g_autoptr(LrgMeshData) mesh = NULL;

		while (high - low > 1u)
		{
			const guint half = (low + high) / 2u;

			if (sums[half] <= want)
				low = half;
			else
				high = half;
		}
		a = p + 3u * t[3u * low];
		b = p + 3u * t[3u * low + 1u];
		c = p + 3u * t[3u * low + 2u];
		if (u + v > 1.0)
		{
			u = 1.0 - u;
			v = 1.0 - v;
		}
		for (k = 0; k < 3; k++)
		{
			place[k] = a[k] + u * ((gdouble) b[k] - a[k]) + v * ((gdouble) c[k] - a[k]);
			along[k] = (gdouble) b[k] - a[k];
			away += (place[k] - at[k]) * (place[k] - at[k]);
		}
		away = sqrt (away);
		normal[0] = along[1] * ((gdouble) c[2] - a[2]) - along[2] * ((gdouble) c[1] - a[1]);
		normal[1] = along[2] * ((gdouble) c[0] - a[0]) - along[0] * ((gdouble) c[2] - a[2]);
		normal[2] = along[0] * ((gdouble) c[1] - a[1]) - along[1] * ((gdouble) c[0] - a[0]);
		length = sqrt (normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
		if (!(length > 0.0))
			continue;
		for (k = 0; k < 3; k++)
			normal[k] /= length;
		length = MAX (sqrt (along[0] * along[0] + along[1] * along[1] + along[2] * along[2]), 1e-12);
		lrg_math3d_identity (local);
		for (k = 0; k < 3; k++)
		{
			local[k] = (gfloat) (along[k] / length);
			local[8 + k] = (gfloat) normal[k];
			local[12 + k] = (gfloat) (place[k] - 0.5 * thick * normal[k]);
		}
		local[4] = local[9] * local[2] - local[10] * local[1];
		local[5] = local[10] * local[0] - local[8] * local[2];
		local[6] = local[8] * local[1] - local[9] * local[0];
		lrg_math3d_multiply (entity, local, frame);
		for (k = 0; k < 6; k++)
		{
			const gdouble turn = 2.0 * G_PI * (k + 0.7 * (failure_unit (luck) - 0.5)) / 6.0;
			const gdouble far = r * (0.6 + 0.6 * failure_unit (luck));

			corners[2u * k] = far * cos (turn);
			corners[2u * k + 1u] = far * sin (turn);
		}
		mesh = _lrg_failure_pieces_make_prism (corners, 6, MIN (thick, r), middle, &own);
		if (mesh == NULL)
			continue;
		size[0] = size[1] = (gfloat) (1.7 * r);
		size[2] = (gfloat) MIN (thick, r);
		/* what is near goes along, the rest only falls, a little outwards */
		push[0] = 0.4 * (failure_unit (luck) - 0.5);
		push[1] = 0.4 * (failure_unit (luck) - 0.5);
		push[2] = 0.2 + 0.6 * mark->back_speed * exp (-away / 0.05);
		throw_piece (self, world, mesh, material, color, frame, zero, push, size, density * area * MIN (thick, r), 4.0, "Shard", luck);
	}
}

/* Something solid that broke by a blow both had a share in: chunks through all of it,
 * smaller where it was hit, that have its speed.  FALSE: its mesh does not close. */
static gboolean
come_asunder (LrgFailureComponent  *self,
              LrgWorld3D           *world,
              const LrgFailureMark *mark,
              const gdouble        *at,
              guint64              *luck)
{
	const LrgMeshData        *base = _lrg_failure_sheet_get_base (self->sheet);
	LrgMeshRendererComponent *looks = renderer_of (self);
	GObject                  *material = looks != NULL ? lrg_mesh_renderer_component_get_material (looks) : NULL;
	const gdouble             density = CLAMP (ask_component (self, "density", 293.15, 0.0, 0.0), 1.0, 1e5);
	g_autoptr(LrgFracture)    cracks = lrg_fracture_new ();
	g_autoptr(GError)         error = NULL;
	gfloat                    color[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	const gfloat              hit[3] = { (gfloat) at[0], (gfloat) at[1], (gfloat) at[2] };
	gfloat                    entity[16];
	gsize                     n_floats = 0;
	gsize                     n_indices = 0;
	const gfloat             *p = lrg_mesh_data_get_positions (base, &n_floats);
	const guint32            *t = lrg_mesh_data_get_indices (base, &n_indices);
	gdouble                   scale;
	guint                     i;
	guint                     k;

	if (!lrg_fracture_set_mesh (cracks, (guint) (n_floats / 3u), p, NULL, (guint) n_indices, t, NULL, &error))
	{
		g_debug ("failure-panel3d: no chunks: %s", error->message);
		return FALSE;
	}
	/* as many as there are pieces of the size the cracks leave */
	g_object_set (cracks, "seed", (guint) (failure_random (luck) & 0x7fffffffu), "density", (gfloat) density, "chunk-count",
	              (guint) CLAMP (mark->back_mass / (density * MAX (pow (0.6 * MAX (mark->fragment_size, 1e-3), 3.0), 1e-12)), 6.0, CLAMP (self->max_pieces / 3u, 6u, 32u)), NULL);
	lrg_fracture_set_impact_point (cracks, hit);
	if (!lrg_fracture_build (cracks, &error))
	{
		g_debug ("failure-panel3d: no chunks: %s", error->message);
		return FALSE;
	}
	if (looks != NULL)
		lrg_mesh_renderer_component_get_color (looks, color);
	sheet_matrix (self, entity);
	self->burst = TRUE;
	_lrg_failure_pieces_set_solid (self->pieces, TRUE);
	/* what was wound up drives them apart, the same energy for each kilogram */
	scale = mark->back_speed;
	for (i = 0; i < lrg_fracture_get_chunk_count (cracks); i++)
	{
		LrgFractureChunk      *chunk = lrg_fracture_get_chunk (cracks, i);
		g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new ();
		guint                  n = 0;
		guint                  m = 0;
		const gfloat          *q = lrg_fracture_chunk_get_positions (chunk, &n);
		const guint32         *u = lrg_fracture_chunk_get_indices (chunk, &m);
		gfloat                 middle[3];
		gfloat                 low[3];
		gfloat                 high[3];
		gfloat                 size[3];
		gdouble                local[3];
		gdouble                v[3];
		gdouble                away = 0.0;
		guint                  j;

		lrg_fracture_chunk_get_center_of_mass (chunk, middle);
		lrg_fracture_chunk_get_bounds (chunk, low, high);
		for (j = 0; j + 2u < n; j += 3)
			(void) lrg_mesh_data_add_vertex (mesh, q[j] - middle[0], q[j + 1u] - middle[1], q[j + 2u] - middle[2]);
		for (j = 0; j + 2u < m; j += 3)
			lrg_mesh_data_add_triangle (mesh, u[j], u[j + 1u], u[j + 2u]);
		lrg_mesh_data_compute_normals (mesh, 20.0f);
		for (k = 0; k < 3; k++)
		{
			/* a crooked piece is smaller than the box round it, and none begins in another */
			size[k] = 0.62f * (high[k] - low[k]);
			local[k] = middle[k];
			v[k] = middle[k] - at[k];
			away += v[k] * v[k];
		}
		away = MAX (sqrt (away), 1e-6);
		for (k = 0; k < 3; k++)
			v[k] *= scale / away;
		throw_piece (self, world, mesh, material, color, entity, local, v, size, density * lrg_fracture_chunk_get_volume (chunk), 4.0, "Chunk", luck);
	}
	_lrg_failure_pieces_set_solid (self->pieces, FALSE);
	return TRUE;
}

/* what broke out is weighed no longer */
static void
lighten (LrgFailureComponent *self)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent *weight = lrg_entity3d_get_component (entity, LRG_TYPE_WEIGHT_COMPONENT);
	LrgComponent *body = lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	const gdouble lost = lrg_failure_sheet_get_lost_mass (self->sheet);
	const gdouble more = lost - self->taken;

	if (!is_on (self, LRG_FAILURE_PART_SCARS) || lrg_failure_sheet_is_gone (self->sheet) || !(more > 1e-6))
		return;
	self->taken = lost;
	if (weight != NULL && lrg_component_get_enabled (weight) && !(body != NULL && lrg_rigid_body_component_get_mass_given (LRG_RIGID_BODY_COMPONENT (body))))
	{
		LrgWeight *thing = lrg_weight_component_get_weight (LRG_WEIGHT_COMPONENT (weight));
		LrgMass    piece;
		gdouble    at[3] = { self->struck[0], self->struck[1], self->struck[2] };

		lrg_mass_init_point (&piece, more, at);
		/* near an edge the numbers may not add up for a point: then from the middle */
		if (thing != NULL && !lrg_weight_take_away (thing, &piece))
		{
			LrgMass all;

			lrg_weight_get_mass (thing, &all);
			lrg_mass_init_point (&piece, more, all.center);
			(void) lrg_weight_take_away (thing, &piece);
		}
	}
	/* a body that goes by its weight3d follows by itself; what breaks to pieces later
	 * shares out what is left of it there */
	if (_lrg_weight_component_of (entity) != NULL && !(body != NULL && lrg_rigid_body_component_get_mass_given (LRG_RIGID_BODY_COMPONENT (body))))
		return;
	if (body != NULL && self->dynamics != NULL && self->bound != G_MAXUINT)
	{
		const gdouble now = lrg_dynamics_world_get_mass (self->dynamics, self->bound);

		if (now > more)
			(void) lrg_dynamics_world_set_mass (self->dynamics, self->bound, (gfloat) (now - more), NULL);
	}
}

enum { IN_FRONT = 1, BEHIND = 2 };

/* chips and dust */
static void
fly_off (LrgFailureComponent *self,
         LrgWorld3D          *world,
         const Flight        *flight,
         guint                sides)
{
	const LrgFailureMark *mark = &flight->mark;
	const gdouble        *point = flight->point;
	const gfloat         *frame = flight->frame;
	const gfloat         *at = flight->at;
	const gdouble         thick = flight->thick;
	const gdouble         turn = flight->turn;
	LrgSubstance         *made = flight->made;
	guint64               luck = flight->luck;
	guint                 i;
	guint                 k;
	LrgFailureLayer   about;
	g_autoptr(GArray) pieces = NULL;
	const gdouble     side = point[2] > 0.0 ? 1.0 : -1.0;
	gdouble           dust[2] = { 0.0, 0.0 };

	memset (&about, 0, sizeof about);
	about.ask = made != self->made ? (LrgSubstanceAskFunc) lrg_substance_ask : ask_component;
	about.substance = made != self->made ? (gpointer) made : (gpointer) self;
	about.thickness = thick;
	about.temperature = 293.15;
	pieces = lrg_failure_mark_make_pieces (mark, &about, luck, (guint) CLAMP (MIN (self->max_pieces / 3u + 1u, 40u) * _lrg_failure_settings_splinter_amount (self->rules), 1.0, 4096.0));
	for (i = 0; i < pieces->len; i++)
	{
		const LrgFailurePiece *piece = &g_array_index (pieces, LrgFailurePiece, i);
		const gboolean         back = piece->velocity[2] > 0.0;
		g_autoptr(LrgMeshData) mesh = NULL;
		gdouble                local[3];
		gdouble                v[3];
		gfloat                 size[3] = { (gfloat) piece->size[0], (gfloat) piece->size[1], (gfloat) piece->size[2] };

		if ((sides & (back ? BEHIND : IN_FRONT)) == 0)
			continue;
		/* what is smaller than a pin's head hangs in the air */
		if (piece->kind == LRG_FAILURE_PIECE_DUST || piece->size[0] < 8e-4)
		{
			dust[back] += piece->mass;
			continue;
		}
		mesh = _lrg_failure_pieces_make_shape (piece, failure_random (&luck));
		/* from the grain to the panel; it begins outside of it */
		local[0] = point[0] + piece->position[0] * cos (turn) - piece->position[1] * sin (turn);
		local[1] = point[1] + piece->position[1] * cos (turn) + piece->position[0] * sin (turn);
		local[2] = side * ((back ? -0.5 : 0.5) * thick + (back ? -1.0 : 1.0) * (0.5 * piece->size[2] + 1e-3));
		v[0] = piece->velocity[0] * cos (turn) - piece->velocity[1] * sin (turn);
		v[1] = piece->velocity[1] * cos (turn) + piece->velocity[0] * sin (turn);
		v[2] = -side * piece->velocity[2];
		throw_piece (self, world, mesh, NULL, flight->color, frame, local, v, size, piece->mass,
		             MIN (0.5 * sqrt (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) / MAX (piece->size[0], 1e-3), 60.0), "Chip", &luck);
	}
	/* what crumbles makes dust: a twentieth of it hangs in the air */
	if (mark->way == LRG_FAILURE_WAY_CRATER || mark->way == LRG_FAILURE_WAY_CRACK || mark->way == LRG_FAILURE_WAY_SPLINTER)
	{
		const gdouble share = _lrg_failure_settings_k (self->rules, mark->way == LRG_FAILURE_WAY_CRATER ? FAILURE_K_DUST_CRATER : FAILURE_K_DUST_SPLINTER);
		gfloat        out[3];
		gfloat        from[3];

		for (k = 0; k < 3; k++)
			out[k] = (gfloat) side * frame[8 + k];
		if (sides & IN_FRONT)
			puff (self, world, made, at, out, dust[0] + share * mark->front_mass, mark->front_speed, 0.9 * mark->crater_radius);
		for (k = 0; k < 3; k++)
		{
			from[k] = at[k] - out[k] * (gfloat) thick;
			out[k] = -out[k];
		}
		if (mark->back_mass > 0.0 && (sides & BEHIND))
			puff (self, world, made, from, out, dust[1] + share * mark->back_mass, mark->back_speed, 0.9 * MAX (mark->scab_radius, mark->exit_radius));
	}
}

static void
flight_clear (gpointer data)
{
	g_clear_object (&((Flight *) data)->made);
}

static void
on_struck (LrgFailureSheet      *sheet,
           const LrgFailureMark *mark,
           const gdouble        *point,
           const gdouble        *way,
           LrgFailureComponent  *self)
{
	/* whoever hears of it may take the last hold of the thing */
	g_autoptr(LrgFailureComponent) keep = g_object_ref (self);
	LrgWorld3D       *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgFailureSheet  *layer;
	LrgSubstance     *made = self->made;
	gfloat            frame[16];
	gfloat            at[3];
	gfloat            fly[3];
	gfloat            color[4];
	gdouble           own_point[3];
	gdouble           own_way[3];
	gdouble           thick;
	gdouble           turn;
	guint64           luck;
	guint             index = 0;
	guint             k;

	if (world == NULL)
		return;
	sheet_matrix (self, frame);
	layer = _lrg_failure_sheet_get_struck (sheet, &index);
	if (index < self->coats->len && index > 0)
		made = g_array_index (self->coats, FailureCoat, index).substance;
	lrg_failure_sheet_get_size (layer, NULL, NULL, &thick);
	for (k = 0; k < 3; k++)
	{
		at[k] = (gfloat) (frame[12 + k] + frame[k] * point[0] + frame[4 + k] * point[1] + frame[8 + k] * point[2]);
		fly[k] = (gfloat) (frame[k] * way[0] + frame[4 + k] * way[1] + frame[8 + k] * way[2]);
		self->struck[side_of (self, k)] = (gfloat) point[k];
	}
	if (self->unfolds && is_on (self, LRG_FAILURE_PART_SCARS) && !self->is_mesh)
	{
		const gdouble now = self->clock;

		g_array_set_size (self->births, MAX (_lrg_failure_sheet_get_next (layer), 1u));
		g_array_index (self->births, gdouble, self->births->len - 1u) = now;
	}
	if (is_on (self, LRG_FAILURE_PART_SCARS))
		_lrg_failure_net_tell (world, lrg_component_get_entity (LRG_COMPONENT (self)), layer, index);
	g_signal_emit (self, signals[SIGNAL_STRUCK], 0, mark, at, fly);
	/* whoever heard of it may have taken the level apart */
	if (lrg_component_get_world3d (LRG_COMPONENT (self)) != world || self->sheet != sheet)
		return;
	/* from here on in the frame of what was hit: its middle, z out of its face */
	if (self->is_mesh)
	{
		gdouble axes[9];
		gfloat  local[16];
		gfloat  whole[16];

		_lrg_failure_sheet_get_struck_frame (sheet, axes, &thick);
		lrg_math3d_identity (local);
		for (k = 0; k < 9; k++)
			local[4u * (k / 3u) + k % 3u] = (gfloat) axes[k];
		for (k = 0; k < 3; k++)
		{
			local[12 + k] = (gfloat) (point[k] - 0.5 * thick * axes[6 + k]);
			own_way[k] = way[0] * axes[3u * k] + way[1] * axes[3u * k + 1u] + way[2] * axes[3u * k + 2u];
		}
		lrg_math3d_multiply (frame, local, whole);
		memcpy (frame, whole, sizeof frame);
		own_point[0] = own_point[1] = 0.0;
		own_point[2] = 0.5 * thick;
		turn = 0.0;
	}
	else
	{
		const gdouble side = way[2] < 0.0 ? 0.5 : -0.5;

		/* a layer lies off the middle of the whole */
		for (k = 0; k < 3; k++)
			frame[12 + k] += frame[8 + k] * (gfloat) (point[2] - side * thick);
		memcpy (own_way, way, sizeof own_way);
		own_point[0] = point[0];
		own_point[1] = point[1];
		own_point[2] = side * thick;
		turn = self->grain * G_PI / 180.0;
	}
	point = own_point;
	way = own_way;
	luck = is_on (self, LRG_FAILURE_PART_SCARS) ? (guint64) lrg_failure_sheet_get_version (sheet) * 7919u + 17u : (++self->luck) * 104729u;
	inside_look (self, made, color);
	/* only projectiles have a limit */
	if (mark->limit > 0.0 && !mark->through && !mark->stuck)
		drop_bullet (self, world, mark, point, way, frame, &luck);
	/* a pane that stays whole gives no shards */
	if (mark->way == LRG_FAILURE_WAY_SHATTER && mark->through && is_on (self, LRG_FAILURE_PART_SCARS)
	    && lrg_entity3d_get_component (lrg_component_get_entity (LRG_COMPONENT (self)), LRG_TYPE_DESTRUCTIBLE_COMPONENT) != NULL)
	{
		/* it has pieces of its own: hand_on() */
	}
	else if (mark->way == LRG_FAILURE_WAY_SHATTER && mark->through && is_on (self, LRG_FAILURE_PART_SCARS))
	{
		if (self->is_mesh && self->shared && !self->hollow && come_asunder (self, world, mark, (const gdouble[3]) { self->struck[0], self->struck[1], self->struck[2] }, &luck))
		{
			/* in solid pieces */
		}
		else if (self->is_mesh)
			fly_apart (self, world, mark, thick, (const gdouble[3]) { self->struck[0], self->struck[1], self->struck[2] }, &luck);
		else
			fall_apart (self, world, layer, made, mark, point, frame, &luck);
	}
	else if (mark->front_mass + mark->back_mass > 0.0)
	{
		Flight flight;

		memset (&flight, 0, sizeof flight);
		flight.mark = *mark;
		flight.thick = thick;
		flight.turn = turn;
		flight.made = made;
		flight.luck = luck;
		memcpy (flight.color, color, sizeof color);
		memcpy (flight.point, point, sizeof flight.point);
		memcpy (flight.frame, frame, sizeof frame);
		memcpy (flight.at, at, sizeof at);
		if (self->unfolds && mark->back_mass > 0.0 && mark->energy_in > 0.0)
		{
			/* behind it nothing flies before the blow has got there */
			const gdouble fast = sqrt (2.0 * mark->energy_in / MAX (mark->mass_out, 1e-6));

			fly_off (self, world, &flight, IN_FRONT);
			flight.due = self->clock + thick / MAX (0.5 * (fast + (mark->through ? mark->speed_out : 0.0)), 1.0);
			if (made != NULL)
				g_object_ref (made);
			g_array_append_val (self->flights, flight);
		}
		else
			fly_off (self, world, &flight, IN_FRONT | BEHIND);
	}
}

/* ==========================================================================
 * In the level
 * ========================================================================== */

static void
clear_coat (gpointer data)
{
	g_clear_object (&((FailureCoat *) data)->substance);
}

/* The file a renderer shows, when it is a glTF one; (transfer full) (nullable) */
static gchar *
gltf_file_of (LrgMeshRendererComponent *looks)
{
	const gchar      *asset = lrg_mesh_renderer_component_get_mesh_asset (looks);
	LrgAssetManager  *assets = lrg_mesh_renderer_component_get_asset_manager (looks);
	const gchar      *known = _lrg_mesh_renderer_component_get_mesh_file (looks);
	g_autofree gchar *file = NULL;
	g_autofree gchar *low = NULL;

	if (asset == NULL || *asset == '\0')
		return NULL;
	file = known != NULL ? g_strdup (known) : assets != NULL ? lrg_asset_manager_resolve_reference (assets, asset) : NULL;
	if (file == NULL && g_file_test (asset, G_FILE_TEST_IS_REGULAR))
		file = g_strdup (asset);
	low = g_ascii_strdown (file != NULL ? file : "", -1);
	return g_str_has_suffix (low, ".glb") || g_str_has_suffix (low, ".gltf") ? g_steal_pointer (&file) : NULL;
}

static void
gltf_map (LrgGltfGeometry *geometry,
          LrgMaterial     *material,
          LrgMaterialSlot  slot,
          gint             image)
{
	g_autoptr(GrlImage)   pixels = image >= 0 && IsWindowReady () ? lrg_gltf_geometry_load_image (geometry, (guint) image, NULL) : NULL;
	g_autoptr(GrlTexture) texture = pixels != NULL ? grl_texture_new_from_image (pixels) : NULL;

	if (texture != NULL)
		lrg_material_set_texture (material, slot, texture);
}

/* A glTF file has its pictures inside, and they are gone with the model when the scars are
 * drawn: each of its materials becomes one of ours, in the slot mesh_of() gave it. */
static void
keep_gltf_looks (LrgMeshRendererComponent *looks,
                 const gchar              *file)
{
	g_autoptr(LrgGltfGeometry) geometry = lrg_gltf_geometry_new_from_file (file, NULL);
	guint                      i;

	for (i = 0; geometry != NULL && i < lrg_gltf_geometry_get_material_count (geometry); i++)
	{
		g_autoptr(LrgMaterial) material = NULL;
		LrgGltfAlphaMode       mode;
		gfloat                 color[4];
		gfloat                 a = 1.0f;
		gfloat                 b = 1.0f;
		gint                   image;

		if (lrg_mesh_renderer_component_get_slot_material (looks, i) != NULL)
			continue;
		material = lrg_material_new ();
		lrg_material_set_name (material, lrg_gltf_geometry_get_material_name (geometry, i));
		if (lrg_gltf_geometry_get_material_color (geometry, i, color))
			lrg_material_set_base_color (material, color[0], color[1], color[2], color[3]);
		gltf_map (geometry, material, LRG_MATERIAL_SLOT_ALBEDO, lrg_gltf_geometry_get_material_image (geometry, i));
		image = lrg_gltf_geometry_get_material_normal_image (geometry, i, &a);
		if (image >= 0)
			lrg_material_set_normal_scale (material, a);
		gltf_map (geometry, material, LRG_MATERIAL_SLOT_NORMAL, image);
		image = lrg_gltf_geometry_get_material_metallic_image (geometry, i, &a, &b);
		lrg_material_set_metallic (material, a);
		lrg_material_set_roughness (material, b);
		gltf_map (geometry, material, LRG_MATERIAL_SLOT_ORM, image);
		image = lrg_gltf_geometry_get_material_emissive_image (geometry, i, color);
		a = MAX (color[0], MAX (color[1], color[2]));
		if (a > 0.0f)
		{
			lrg_material_set_emission_color (material, powf (color[0] / a, 1.0f / 2.2f), powf (color[1] / a, 1.0f / 2.2f), powf (color[2] / a, 1.0f / 2.2f));
			lrg_material_set_emission_strength (material, powf (a, 1.0f / 2.2f));
			gltf_map (geometry, material, LRG_MATERIAL_SLOT_EMISSION, image);
		}
		mode = lrg_gltf_geometry_get_material_alpha_mode (geometry, i, &a);
		if (mode == LRG_GLTF_ALPHA_MODE_MASK)
		{
			lrg_material_set_blend_mode (material, LRG_MATERIAL_BLEND_CUTOUT);
			lrg_material_set_alpha_cutoff (material, a);
		}
		else if (mode == LRG_GLTF_ALPHA_MODE_BLEND)
			lrg_material_set_blend_mode (material, LRG_MATERIAL_BLEND_ALPHA);
		lrg_material_set_double_sided (material, lrg_gltf_geometry_get_material_double_sided (geometry, i));
		lrg_mesh_renderer_component_set_slot_material (looks, i, material);
	}
}

/* which @file it is and how it is now; (transfer full) */
static gchar *
file_as_it_is (const gchar *file)
{
	GStatBuf about;

	if (g_stat (file, &about) != 0)
		return g_strdup (file);
	return g_strdup_printf ("%s %" G_GINT64_FORMAT " %" G_GINT64_FORMAT, file, (gint64) about.st_mtime, (gint64) about.st_size);
}

/* The triangles one sees, in the frame of the entity; (transfer full) (nullable).  Who
 * cannot join tries again with each step: a file that has none is not read again until it
 * changes. */
static LrgMeshData *
mesh_of (LrgFailureComponent      *self,
         LrgMeshRendererComponent *looks)
{
	const LrgMeshData *data = lrg_mesh_renderer_component_get_mesh_data (looks);
	GrlModel          *model = lrg_mesh_renderer_component_get_model (looks);
	const gchar       *asset = lrg_mesh_renderer_component_get_mesh_asset (looks);

	if (data != NULL)
		return lrg_mesh_data_copy (data);
	if (asset != NULL && *asset != '\0')
	{
		LrgAssetManager  *assets = lrg_mesh_renderer_component_get_asset_manager (looks);
		const gchar      *known = _lrg_mesh_renderer_component_get_mesh_file (looks);
		g_autofree gchar *file = known != NULL ? g_strdup (known) : assets != NULL ? lrg_asset_manager_resolve_reference (assets, asset) : NULL;
		g_autofree gchar *low = NULL;

		if (file == NULL && g_file_test (asset, G_FILE_TEST_IS_REGULAR))
			file = g_strdup (asset);
		low = g_ascii_strdown (file != NULL ? file : "", -1);
		if (g_str_has_suffix (low, ".obj") || g_str_has_suffix (low, ".glb") || g_str_has_suffix (low, ".gltf"))
		{
			g_autofree gchar *now = file_as_it_is (file);

			if (g_strcmp0 (now, self->barren) == 0)
				return NULL;
			/* until something came out of it: lrg_failure_component_join() */
			g_free (self->barren);
			self->barren = g_steal_pointer (&now);
		}
		if (g_str_has_suffix (low, ".obj"))
			return lrg_mesh_data_new_from_obj (file, NULL);
		if (g_str_has_suffix (low, ".glb") || g_str_has_suffix (low, ".gltf"))
		{
			g_autoptr(LrgGltfGeometry) geometry = lrg_gltf_geometry_new_from_file (file, NULL);
			LrgMeshData               *all = lrg_mesh_data_new ();
			guint                      i;

			for (i = 0; geometry != NULL && i < lrg_gltf_geometry_get_primitive_count (geometry); i++)
			{
				guint                  n_vertices = 0;
				guint                  n_indices = 0;
				const gfloat          *positions = lrg_gltf_geometry_get_positions (geometry, i, &n_vertices);
				const guint32         *indices = lrg_gltf_geometry_get_indices (geometry, i, &n_indices);
				const gfloat          *uvs = lrg_gltf_geometry_get_texcoords (geometry, i);
				const guint8          *colors = lrg_gltf_geometry_get_colors (geometry, i);
				const gint             material = lrg_gltf_geometry_get_primitive_material (geometry, i);
				g_autoptr(LrgMeshData) one = lrg_mesh_data_new_from_triangles (positions, 3u * n_vertices, indices, n_indices, NULL);
				gfloat                 m[6];
				guint                  k;

				if (one == NULL)
					continue;
				if (lrg_gltf_geometry_get_normals (geometry, i) != NULL)
					lrg_mesh_data_set_normals (one, lrg_gltf_geometry_get_normals (geometry, i), (gsize) n_vertices * 3u);
				else
					lrg_mesh_data_compute_normals (one, 40.0f);
				if (uvs != NULL)
				{
					lrg_mesh_data_set_uvs (one, uvs, (gsize) n_vertices * 2u);
					if (material >= 0 && lrg_gltf_geometry_get_material_uv_transform (geometry, (guint) material, m))
					{
						gfloat *e = lrg_mesh_data_edit_uvs (one);

						for (k = 0; k < n_vertices; k++)
						{
							const gfloat u = e[2u * k];
							const gfloat v = e[2u * k + 1u];

							e[2u * k] = m[0] * u + m[1] * v + m[2];
							e[2u * k + 1u] = m[3] * u + m[4] * v + m[5];
						}
					}
				}
				if (colors != NULL)
				{
					gfloat *e = lrg_mesh_data_edit_colors (one);

					for (k = 0; k < n_vertices; k++)
					{
						const gfloat c[4] = { colors[4u * k] / 255.0f, colors[4u * k + 1u] / 255.0f, colors[4u * k + 2u] / 255.0f, colors[4u * k + 3u] / 255.0f };

						lrg_mesh_data_color_from_srgb (c, e + 4u * k);
					}
				}
				/* each material of the file is a slot, so that it can keep its looks */
				lrg_mesh_data_begin_submesh (all, lrg_gltf_geometry_get_primitive_node_name (geometry, i), (guint) MAX (material, 0));
				lrg_mesh_data_append (all, one, NULL);
			}
			return all;
		}
	}
	if (model != NULL)
		return lrg_mesh_data_new_from_model (model, NULL);
	if (asset == NULL || *asset == '\0')
	{
		gfloat               params[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		g_autoptr(LrgUvMesh) uv = NULL;

		_lrg_trace_primitive_params (looks, lrg_mesh_renderer_component_get_primitive (looks), params);
		uv = lrg_uv_mesh_new_primitive (lrg_mesh_renderer_component_get_primitive (looks), params);
		return uv != NULL ? lrg_mesh_data_new_from_uv_mesh (uv) : NULL;
	}
	return NULL;
}

gboolean
lrg_failure_component_join (LrgFailureComponent  *self,
                            GError              **error)
{
	LrgEntity3D                *entity;
	LrgWorld3D                 *world;
	LrgMeshRendererComponent   *looks;
	g_autoptr(LrgFailureSheet)  sheet = NULL;
	g_autoptr(LrgMeshData)      mesh = NULL;
	g_autofree gchar           *id = NULL;
	gfloat                      frame[16];
	gfloat                      all[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat               *m;
	gboolean                    cube;
	gboolean                    hollow = FALSE;
	guint                       k;

	g_return_val_if_fail (LRG_IS_FAILURE_COMPONENT (self), FALSE);
	if (self->sheet != NULL)
		return TRUE;
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	looks = renderer_of (self);
	if (entity == NULL || world == NULL || looks == NULL)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "failure-panel3d needs a mesh renderer on its entity, and the entity in a world");
		return FALSE;
	}
	m = lrg_entity3d_peek_world_matrix (entity);
	for (k = 0; k < 3; k++)
	{
		self->scale[k] = sqrtf (m[4 * k] * m[4 * k] + m[4 * k + 1] * m[4 * k + 1] + m[4 * k + 2] * m[4 * k + 2]);
		if (!(self->scale[k] > 0.0f) || !isfinite (self->scale[k]))
		{
			g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT, "failure-panel3d: its entity has no size");
			return FALSE;
		}
	}
	cube = lrg_mesh_renderer_component_get_mesh_asset (looks) == NULL && lrg_mesh_renderer_component_get_mesh_data (looks) == NULL
	       && lrg_mesh_renderer_component_get_primitive (looks) == LRG_PRIMITIVE_CUBE;
	if (cube)
	{
		gfloat thin;
		gfloat middle;

		lrg_mesh_renderer_component_get_size (looks, all);
		for (k = 0; k < 3; k++)
			all[k] *= self->scale[k];
		thin = MIN (MIN (all[0], all[1]), all[2]);
		middle = MAX (MIN (all[0], all[1]), MIN (MAX (all[0], all[1]), all[2]));
		if (!(thin > 0.0f) || !isfinite (all[0] + all[1] + all[2]))
		{
			g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT, "failure-panel3d: the cube has no size");
			return FALSE;
		}
		/* a crate, a post and a brick have sides too: they are no panels */
		cube = thin <= 0.42f * middle;
	}
	self->is_mesh = !cube;
	self->hollow = FALSE;
	if (!cube)
	{
		gfloat *p;
		guint   i;

		mesh = mesh_of (self, looks);
		if (mesh == NULL || lrg_mesh_data_get_n_triangles (mesh) == 0)
		{
			g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT, "failure-panel3d: there are no triangles to work on");
			return FALSE;
		}
		g_clear_pointer (&self->barren, g_free);
		p = lrg_mesh_data_edit_positions (mesh);
		for (i = 0; i < 3u * lrg_mesh_data_get_n_vertices (mesh); i++)
			p[i] *= self->scale[i % 3u];
		g_clear_pointer (&self->original, lrg_mesh_data_free);
		if (lrg_mesh_renderer_component_get_mesh_data (looks) != NULL)
			self->original = lrg_mesh_data_copy (lrg_mesh_renderer_component_get_mesh_data (looks));
	}
	self->axis = all[0] < all[1] && all[0] < all[2] ? 0u : all[1] < all[2] ? 1u : 2u;
	id = g_strdup_printf ("failure/%s", lrg_entity3d_get_guid (entity) != NULL ? lrg_entity3d_get_guid (entity) : lrg_entity3d_get_name (entity));
	/* made in code they have no id: numbered in the order they come */
	for (k = 2; lrg_destruction_world_lookup (lrg_world3d_get_destruction (world), id) != NULL; k++)
	{
		g_free (id);
		id = g_strdup_printf ("failure/%s-%u", lrg_entity3d_get_name (entity), k);
	}
	look_up (self);
	g_array_set_size (self->coats, 0);
	/* numbers of its own are those of one material */
	if (self->ask == NULL && (self->table == NULL || g_hash_table_size (self->table) == 0))
	{
		g_autoptr(GArray) coats = _lrg_failure_coupling_coats (entity, self->made_of, cube ? all[self->axis] : 0.0, &hollow);

		for (k = 0; k < coats->len; k++)
		{
			FailureCoat coat = g_array_index (coats, FailureCoat, k);

			/* more than a sheet can have: the last one is as thick as all that follow */
			if (self->coats->len == FAILURE_SHEET_MAX_LAYERS)
			{
				g_array_index (self->coats, FailureCoat, FAILURE_SHEET_MAX_LAYERS - 1u).thickness += coat.gap + coat.thickness;
				continue;
			}
			g_object_ref (coat.substance);
			g_array_append_val (self->coats, coat);
		}
		if (coats->len > FAILURE_SHEET_MAX_LAYERS)
			g_warning ("failure-panel3d: %s has %u layers, of which the first %u break by themselves",
			           lrg_entity3d_get_name (entity) != NULL ? lrg_entity3d_get_name (entity) : "a thing", coats->len, FAILURE_SHEET_MAX_LAYERS);
		if (self->coats->len > 0)
			g_set_object (&self->made, g_array_index (self->coats, FailureCoat, 0).substance);
	}
	if (self->made != NULL && lrg_entity3d_get_component (entity, LRG_TYPE_AIR_SURFACE_COMPONENT) == NULL &&
	    lrg_substance_part_get_state (G_OBJECT (entity), "sound") == LRG_SUBSTANCE_SWITCH_UNSAID &&
	    lrg_substance_part_get_state (G_OBJECT (entity), "heat") == LRG_SUBSTANCE_SWITCH_UNSAID)
	{
		/* nobody decided on those: sound and warmth find it made of the same */
		g_autoptr(LrgAirSurfaceComponent) surface = lrg_air_surface_component_new (NULL);
		LrgSubstance                     *most = _lrg_failure_coupling_find (entity, self->made_of, &self->known_as, self->made);
		g_autoptr(LrgAirMaterial)         air = lrg_substance_make_air_material (most != NULL ? most : self->made, cube ? all[self->axis] : 0.05);

		lrg_air_surface_component_set_custom (surface, air);
		_lrg_air_surface_component_set_made (surface);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (surface));
	}
	if (cube)
	{
		const FailureCoat *coats = (const FailureCoat *) self->coats->data;

		sheet = lrg_failure_sheet_new (id, all[(self->axis + 1u) % 3u], all[(self->axis + 2u) % 3u], self->coats->len > 1 ? coats[0].thickness : all[self->axis],
		                               ask_component, self);
		for (k = 1; k < self->coats->len; k++)
			(void) lrg_failure_sheet_add_layer (sheet, coats[k].gap, coats[k].thickness, (LrgSubstanceAskFunc) lrg_substance_ask, coats[k].substance);
	}
	else
	{
		const FailureCoat *coats = (const FailureCoat *) self->coats->data;

		self->hollow = hollow || self->wall > 0.0;
		sheet = lrg_failure_sheet_new_for_mesh (id, mesh, self->wall > 0.0 ? self->wall : hollow ? coats[0].thickness : 0.0, ask_component, self);
		if (!hollow && self->coats->len > 1)
			_lrg_failure_sheet_set_first (sheet, coats[0].thickness);
		for (k = 1; k < self->coats->len; k++)
			(void) lrg_failure_sheet_add_layer (sheet, coats[k].gap, coats[k].thickness > 0.0 ? coats[k].thickness : 1e4,
			                                    (LrgSubstanceAskFunc) lrg_substance_ask, coats[k].substance);
	}
	lrg_failure_sheet_set_support (sheet, self->held, self->backed, self->grain * G_PI / 180.0);
	sheet_matrix (self, frame);
	lrg_failure_sheet_set_transform (sheet, frame);
	/* what falls to pieces works them out of the box it is; with a scar it is none */
	{
		LrgComponent *whole = lrg_entity3d_get_component (entity, LRG_TYPE_DESTRUCTIBLE_COMPONENT);

		if (whole != NULL && lrg_component_get_enabled (whole))
			(void) lrg_destructible_component_prepare (LRG_DESTRUCTIBLE_COMPONENT (whole), NULL);
	}
	if (!lrg_destruction_world_add (lrg_world3d_get_destruction (world), LRG_DESTRUCTIBLE (sheet), error))
		return FALSE;
	self->sheet = g_steal_pointer (&sheet);
	self->shown = self->known = lrg_failure_sheet_get_version (self->sheet);
	self->n_wide = 0;
	self->taken = 0.0;
	look_up (self);
	lrg_failure_sheet_set_settings (self->sheet, rules_of (self));
	g_signal_connect (self->sheet, "struck", G_CALLBACK (on_struck), self);
	return TRUE;
}

/* what a number of a layer is, 0 the first */
static gdouble
ask_coat (LrgFailureComponent *self,
          guint                layer,
          const gchar         *property)
{
	if (layer > 0 && layer < self->coats->len)
		return lrg_substance_ask (g_array_index (self->coats, FailureCoat, layer).substance, property, 293.15, 0.0, 0.0);
	return ask_component (self, property, 293.15, 0.0, 0.0);
}

static void
set_slots (LrgFailureComponent      *self,
           LrgMeshRendererComponent *looks)
{
	GObject    *skin = lrg_mesh_renderer_component_get_effective_material (looks);
	const guint first = self->is_mesh ? MAX (lrg_mesh_data_get_n_material_slots (_lrg_failure_sheet_get_base (self->sheet)), 1u) - 1u : 0u;
	const guint n = self->is_mesh ? 1u : lrg_failure_sheet_get_n_layers (self->sheet);
	guint       i;

	self->slots_from = first + 1u;
	self->slots_to = first + 3u * n;
	/* a material that somebody gave the thing counts for all of it */
	if (self->is_mesh && lrg_mesh_renderer_component_get_material (looks) == NULL)
	{
		g_autofree gchar *file = gltf_file_of (looks);

		if (file != NULL)
			keep_gltf_looks (looks, file);
	}
	for (i = 0; i < n; i++)
	{
		g_autoptr(LrgMaterial) inside = lrg_material_new ();
		g_autoptr(LrgMaterial) crack = lrg_material_new ();
		LrgSubstance          *made = i > 0 && i < self->coats->len ? g_array_index (self->coats, FailureCoat, i).substance : self->made;
		gfloat                 color[4];
		gfloat                 metallic = 0.0f;

		inside_look (self, made, color);
		/* A look with maps says nothing by its number, the metal is in the map; what the
		 * thing is made of knows better: what leads current shines when it is broken. */
		if (made != NULL)
		{
			const gdouble ohms = ask_coat (self, i, "resistivity");

			metallic = ohms > 0.0 && ohms < 1e-5 ? 1.0f : 0.0f;
		}
		else if (LRG_IS_MATERIAL (skin))
			metallic = lrg_material_get_metallic (LRG_MATERIAL (skin)) * (ask_coat (self, i, "strain-at-break") > 0.015 ? 1.0f : 0.0f);
		lrg_material_set_base_color (inside, color[0], color[1], color[2], 1.0f);
		lrg_material_set_roughness (inside, metallic > 0.5f ? 0.35f : 0.95f);
		lrg_material_set_metallic (inside, metallic);
		lrg_mesh_renderer_component_set_slot_material (looks, first + 3u * i + LRG_FAILURE_SHEET_SLOT_INSIDE, i == 0 && self->inside != NULL ? self->inside : inside);
		/* the face of a layer behind another looks like its material */
		if (i > 0)
			lrg_mesh_renderer_component_set_slot_material (looks, 3u * i + LRG_FAILURE_SHEET_SLOT_SKIN, inside);
		color[0] = color[1] = color[2] = 0.92f;
		color[3] = 1.0f;
		/* cracks in glass shine; in stone they are dark */
		if (!read_color (self->crack_color, color))
		{
			const gdouble tough = ask_coat (self, i, "toughness");
			const gdouble tensile = ask_coat (self, i, "tensile-strength");

			if (pow (tough / tensile, 2.0) > 0.003 || ask_coat (self, i, "strain-at-break") > 0.01)
				color[0] = color[1] = color[2] = 0.12f;
		}
		lrg_material_set_base_color (crack, color[0], color[1], color[2], color[3]);
		lrg_material_set_roughness (crack, 0.6f);
		lrg_mesh_renderer_component_set_slot_material (looks, first + 3u * i + LRG_FAILURE_SHEET_SLOT_CRACK, crack);
	}
}

static void
job_unref (Job *job)
{
	if (!g_atomic_int_dec_and_test (&job->ref_count))
		return;
	g_mutex_clear (&job->lock);
	g_cond_clear (&job->ready);
	_lrg_failure_plan_free (job->plan);
	g_clear_pointer (&job->mesh, lrg_mesh_data_free);
	g_free (job);
}

static void
run_job (gpointer data,
         gpointer user_data)
{
	Job         *job = data;
	LrgMeshData *mesh = _lrg_failure_plan_make_mesh (job->plan);

	to_entity (job->sides, job->scale, mesh);
	g_mutex_lock (&job->lock);
	job->mesh = mesh;
	g_cond_signal (&job->ready);
	g_mutex_unlock (&job->lock);
	job_unref (job);
}

#define UNFOLDED (0.015)       /* s after which nothing goes on */

/* A scar as it is @age after the bullet touched, in the times such things take. */
static void
fold (LrgFailureComponent *self,
      FailureScar         *scar,
      const FailureShape  *shape,
      gdouble              age)
{
	LrgFailureMark *mark = &scar->mark;
	const gdouble   density = CLAMP (ask_component (self, "density", 293.15, 0.0, 0.0), 1.0, 1e5);
	const gdouble   stiffness = CLAMP (ask_component (self, "stiffness", 293.15, 0.0, 0.0), 1.0, 1e13);
	const gdouble   stretch = ask_component (self, "strain-at-break", 293.15, 0.0, 0.0);
	const gdouble   mass = MAX (mark->mass_out, 1e-6);
	const gdouble   fast = sqrt (2.0 * mark->energy_in / mass);
	const gdouble   mean = MAX (0.5 * (fast + (mark->through ? mark->speed_out : 0.0)), 1.0);
	const gdouble   behind = age - shape->thick / mean;                 /* s since its tip came out */
	const gdouble   out = behind - mark->length_out / MAX (mark->speed_out, 1.0);
	const gdouble   ease = 1.0 - exp (-MAX (age, 0.0) / MAX (mark->dent_radius / 200.0, 2e-5));

	scar->grown = MAX (_lrg_failure_settings_k (self->rules, FAILURE_K_CRACK_SPEED) * sqrt (stiffness / density) * age, 1e-5);
	mark->dent_depth *= ease;
	mark->crater_depth *= CLAMP (age / 6e-5, 0.02, 1.0);
	mark->scab_depth *= CLAMP (behind / 8e-5, 0.0, 1.0);
	scar->folded = 1.0 - CLAMP (behind / 1.5e-4, 0.0, 1.0);
	/* what stretches far is pushed along like a drum, and swings back over some
	 * thousandths of a second: a spring of 2 E r / (1 - nu^2) under what moves with it */
	if (stretch > 0.5 && mark->energy_layer > 0.0)
	{
		const gdouble r = 0.02;
		const gdouble spring = 2.7 * stiffness * r;
		const gdouble moved = density * G_PI * 4.0 * r * r * MIN (shape->thick, 4.0 * r);
		const gdouble turns = sqrt (spring / moved);
		const gdouble far = MIN (sqrt (mark->energy_layer / spring), 0.03);

		mark->dent_depth += far * sin (turns * age) * exp (-0.35 * turns * age);
		mark->dent_radius = MAX (mark->dent_radius, 4.0 * r);
		/* the hole is as wide as the bullet while that is in it */
		if (mark->through && out < 1.5e-3)
			mark->open_radius = MAX (mark->open_radius, 0.5 * mark->diameter_out * exp (-MAX (out, 0.0) / 3e-4));
	}
	/* it has not come through yet: a hole without an end */
	if (mark->through && behind < 0.0)
	{
		mark->through = FALSE;
		mark->stuck = TRUE;
		mark->radius = MAX (0.5 * mark->diameter_out, 1e-4);
		mark->depth = CLAMP (mean * age, 1e-4, 0.94 * shape->thick);
		mark->open_radius = mark->exit_radius = 0.0;
		mark->petals = 0;
	}
	else if (!mark->through)
		mark->depth = MIN (mark->depth, mean * age);
	_lrg_failure_scar_prepare (scar, shape);
}

/* TRUE while one of the scars that are to be drawn is still coming about */
static gboolean
fold_plan (LrgFailureComponent *self,
           FailurePlan         *plan)
{
	const gdouble now = self->clock;
	gboolean      any = FALSE;
	guint         i;

	if (!self->unfolds || self->is_mesh || plan->n_layers != 1)
		return FALSE;
	for (i = 0; i < plan->layers[0].scars->len; i++)
	{
		FailureScar  *scar = &g_array_index (plan->layers[0].scars, FailureScar, i);
		const gdouble age = scar->number < self->births->len ? now - g_array_index (self->births, gdouble, scar->number) : UNFOLDED;

		if (age >= UNFOLDED)
			continue;
		fold (self, scar, &plan->layers[0].shape, MAX (age, 1e-7));
		any = TRUE;
	}
	return any;
}

static void
start_job (LrgFailureComponent *self)
{
	static gsize        once = 0;
	static GThreadPool *pool = NULL;

	if (g_once_init_enter (&once))
	{
		pool = g_thread_pool_new (run_job, NULL, 2, FALSE, NULL);
		g_once_init_leave (&once, 1);
	}
	self->job = g_new0 (Job, 1);
	self->job->ref_count = 2;
	g_mutex_init (&self->job->lock);
	g_cond_init (&self->job->ready);
	self->job->plan = _lrg_failure_sheet_plan (self->sheet, self->detail);
	{
		guint i;

		for (i = 0; i < 3; i++)
		{
			self->job->sides[i] = side_of (self, i);
			self->job->scale[i] = self->scale[i];
		}
	}
	{
		guint i;

		if (self->memos->len != self->job->plan->n_layers || self->skin_epoch != self->job->plan->epoch)
			g_ptr_array_set_size (self->memos, 0);
		for (i = 0; !self->is_mesh && i < self->job->plan->n_layers; i++)
			self->job->plan->layers[i].memo = i < self->memos->len ? g_ptr_array_index (self->memos, i) : _lrg_failure_memo_new ();
		g_ptr_array_set_free_func (self->memos, NULL);
		g_ptr_array_set_size (self->memos, 0);
		g_ptr_array_set_free_func (self->memos, (GDestroyNotify) _lrg_failure_memo_free);
	}
	self->folding = fold_plan (self, self->job->plan);
	/* what is another shape each time is not worth keeping */
	if (self->folding)
		g_clear_pointer (&self->job->plan->layers[0].memo, _lrg_failure_memo_free);
	/* on a mesh only what is new is worked in */
	if (self->skin != NULL && self->skin_epoch == self->job->plan->epoch)
		self->job->plan->skin = g_steal_pointer (&self->skin);
	g_clear_pointer (&self->skin, _lrg_failure_skin_free);
	self->job->version = lrg_failure_sheet_get_version (self->sheet);
	if (!g_thread_pool_push (pool, self->job, NULL))
		run_job (self->job, NULL);
}

/* what one sees after a change */
static void
show (LrgFailureComponent *self)
{
	LrgMeshRendererComponent *looks = renderer_of (self);
	const guint               version = lrg_failure_sheet_get_version (self->sheet);
	LrgMeshData              *mesh = NULL;

	if (looks == NULL || (version == self->shown && self->job == NULL && !self->folding))
		return;
	/* whole again, or nothing left: at once */
	if (version != self->shown && (lrg_failure_sheet_is_gone (self->sheet) || lrg_failure_sheet_get_n_scars (self->sheet) == 0))
	{
		g_clear_pointer (&self->job, job_unref);
		self->shown = version;
		if (lrg_failure_sheet_is_gone (self->sheet))
			mesh = lrg_mesh_data_new ();
		else if (self->original != NULL)
			mesh = lrg_mesh_data_copy (self->original);
		lrg_mesh_renderer_component_set_mesh_data (looks, mesh);
		self->covered = LRG_COMPONENT (looks);
		g_clear_pointer (&mesh, lrg_mesh_data_free);
		return;
	}
	if (self->job == NULL)
	{
		self->shown = version;
		start_job (self);
	}
	g_mutex_lock (&self->job->lock);
	while (self->waits && self->job->mesh == NULL)
		g_cond_wait (&self->job->ready, &self->job->lock);
	mesh = g_steal_pointer (&self->job->mesh);
	if (mesh != NULL)
	{
		guint i;

		self->skin = g_steal_pointer (&self->job->plan->skin);
		g_ptr_array_set_size (self->memos, 0);
		for (i = 0; i < self->job->plan->n_layers; i++)
			if (self->job->plan->layers[i].memo != NULL)
				g_ptr_array_add (self->memos, g_steal_pointer (&self->job->plan->layers[i].memo));
		self->skin_epoch = self->job->plan->epoch;
	}
	g_mutex_unlock (&self->job->lock);
	if (mesh == NULL)
		return;
	g_clear_pointer (&self->job, job_unref);
	if (!self->has_slots)
		set_slots (self, looks);
	self->has_slots = TRUE;
	lrg_mesh_renderer_component_set_mesh_data (looks, mesh);
	self->covered = LRG_COMPONENT (looks);
	lrg_mesh_data_free (mesh);
}

/* What bodies and the air meet after a change: in the same step for everybody, for
 * where things go depends on it. */
static void
open_up (LrgFailureComponent *self)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent *collider = lrg_entity3d_get_component (entity, LRG_TYPE_COLLIDER_COMPONENT3D);
	const guint   version = lrg_failure_sheet_get_version (self->sheet);
	gdouble       width;
	gdouble       height;
	gdouble       open;

	if (version == self->known)
		return;
	self->known = version;
	open = lrg_failure_sheet_get_open_area (self->sheet, NULL);
	lrg_failure_sheet_get_size (self->sheet, &width, &height, NULL);
	if (collider != NULL)
	{
		LrgColliderComponent3D *shape = LRG_COLLIDER_COMPONENT3D (collider);
		LrgComponent           *body = lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
		const gboolean          moves = body != NULL && lrg_rigid_body_component_get_body_kind (LRG_RIGID_BODY_COMPONENT (body)) != LRG_DYNAMICS_BODY_STATIC;
		const guint             n_wide = _lrg_failure_sheet_count_holes (self->sheet, _lrg_failure_settings_k (self->rules, FAILURE_K_BODY_HOLE));

		if (!self->changed_collider)
			self->kind = lrg_collider_component3d_get_kind (shape);
		if (lrg_failure_sheet_is_gone (self->sheet))
		{
			lrg_component_set_enabled (collider, FALSE);
			self->changed_collider = TRUE;
			/* What moved and is in pieces is no body any more.  Without "striking" it goes on
			 * as one that nobody sees, as it did before there was that. */
			if (self->shared)
				_lrg_rigid_body_component_colliders_changed (entity);
		}
		else if (n_wide > 0 && !moves)
		{
			/* a body of triangles does not move: one that does keeps its box */
			if (n_wide != self->n_wide || !self->changed_collider)
			{
				g_autoptr(LrgMeshData) mesh = _lrg_failure_sheet_make_body (self->sheet, _lrg_failure_settings_k (self->rules, FAILURE_K_BODY_HOLE));
				const gfloat          *p;
				const guint32         *t;
				gsize                  n_floats = 0;
				gsize                  n_indices = 0;

				{
					const guint sides[3] = { side_of (self, 0), side_of (self, 1), side_of (self, 2) };

					to_entity (sides, self->scale, mesh);
				}
				p = lrg_mesh_data_get_positions (mesh, &n_floats);
				t = lrg_mesh_data_get_indices (mesh, &n_indices);
				if (n_indices >= 3)
				{
					lrg_component_set_enabled (collider, TRUE);
					lrg_collider_component3d_set_kind (shape, LRG_COLLIDER3D_MESH);
					lrg_collider_component3d_set_mesh_data (shape, p, (guint) n_floats, t, (guint) n_indices);
					self->changed_collider = TRUE;
				}
			}
		}
		else if (self->changed_collider)
		{
			lrg_component_set_enabled (collider, TRUE);
			lrg_collider_component3d_set_kind (shape, self->kind);
			self->changed_collider = FALSE;
		}
		self->n_wide = n_wide;
	}
	{
		/* holes the cells of the air are too coarse for are leaks in its wall */
		LrgComponent             *own = lrg_entity3d_get_component (entity, LRG_TYPE_AIR_SURFACE_COMPONENT);
		LrgAirSurfaceComponent   *surface;
		g_autoptr(LrgAirMaterial) leaky = NULL;

		if (own == NULL && !(open > 0.0))
			return;
		if (own == NULL)
		{
			g_autoptr(LrgAirSurfaceComponent) made = lrg_air_surface_component_new (NULL);
			g_autoptr(LrgAirMaterial)         material = _lrg_air_material_of_entity (entity, NULL, NULL);

			lrg_air_surface_component_set_custom (made, material);
			_lrg_air_surface_component_set_made (made);
			lrg_entity3d_add_component (entity, LRG_COMPONENT (made));
			own = LRG_COMPONENT (made);
		}
		surface = LRG_AIR_SURFACE_COMPONENT (own);
		if (self->air == NULL)
			self->air = lrg_air_surface_component_ref_material (surface);
		if (self->air == NULL)
			return;
		leaky = lrg_air_material_copy (self->air);
		lrg_air_material_set_leakage (leaky, (gfloat) MIN (lrg_air_material_get_leakage (self->air) + open / (width * height), 1.0));
		lrg_air_surface_component_set_custom (surface, leaky);
	}
}

/* ==========================================================================
 * Bodies that hit it
 * ========================================================================== */

/* Something touched something.  What it is and how fast it came is known now, what
 * it does comes with the next update: nothing may be taken out of the physics here. */
static void
on_contact (LrgDynamicsWorld    *dynamics,
            LrgDynamicsContact  *contact,
            LrgFailureComponent *self)
{
	const gboolean   is_a = contact->body_a == self->bound;
	const guint      other = is_a ? contact->body_b : contact->body_a;
	const gdouble    speed = contact->relative_speed;
	const gdouble    impulse = contact->normal_impulse;
	LrgPhysicsShape *shape;
	gdouble          mass;
	gdouble          size[3];
	gfloat           low[3];
	gfloat           high[3];
	Blow             blow;
	guint            k;

	if (self->bound == G_MAXUINT || (!is_a && contact->body_b != self->bound) || !(speed > 0.05) || !(impulse > 0.0)
	    || !isfinite (speed) || !isfinite (impulse) || self->blows->len >= 32)
		return;
	memset (&blow, 0, sizeof blow);
	blow.body = other;
	/* what of it is behind the point that touches: a plank that comes with its
	 * end is lighter there; what does not move hits with the mass of the panel */
	mass = impulse / speed;
	{
		LrgDynamicsBodyKind kind = LRG_DYNAMICS_BODY_STATIC;
		const gdouble       own = lrg_dynamics_world_get_mass (dynamics, other);

		if (lrg_dynamics_world_get_body_kind (dynamics, other, &kind, NULL) && kind == LRG_DYNAMICS_BODY_DYNAMIC && own > 0.0)
			mass = MIN (mass, own);
	}
	lrg_load_init (&blow.load, LRG_LOAD_BLOW);
	blow.load.nose = LRG_LOAD_NOSE_ROUND;
	blow.load.mass = mass;
	blow.load.speed = speed;
	shape = lrg_dynamics_world_get_shape (dynamics, other);
	if (shape != NULL)
		lrg_physics_shape_get_local_bounds (shape, low, high);
	else if (!lrg_dynamics_world_get_body_aabb (dynamics, other, low, high, NULL))
		return;
	if (_lrg_strike_meet (lrg_component_get_world3d (LRG_COMPONENT (self)), dynamics, contact, self->bound, &blow.both))
	{
		/* what is too slow leaves nothing */
		if (blow.both.strike == NULL)
			return;
		blow.load.seed = ((guint64) lrg_failure_sheet_get_version (self->sheet) << 32) ^ other;
		for (k = 0; k < 3; k++)
		{
			blow.point[k] = contact->point[k];
			blow.way[k] = is_a ? -contact->normal[k] : contact->normal[k];
		}
		g_array_append_val (self->blows, blow);
		return;
	}
	for (k = 0; k < 3; k++)
		size[k] = high[k] - low[k];
	/* across it: the middle one of its three sizes; the ground is as wide as it is */
	blow.load.diameter = MAX (MIN (size[0], size[1]), MIN (MAX (size[0], size[1]), size[2]));
	blow.load.diameter = isfinite (blow.load.diameter) ? CLAMP (blow.load.diameter, 1e-3, 100.0) : 1.0;
	blow.load.seed = ((guint64) lrg_failure_sheet_get_version (self->sheet) << 32) ^ other;
	blow.impulse = (gfloat) impulse;
	for (k = 0; k < 3; k++)
	{
		blow.point[k] = contact->point[k];
		blow.way[k] = is_a ? -contact->normal[k] : contact->normal[k];
	}
	g_array_append_val (self->blows, blow);
}

/* what hits it tells the component; the destruction world does not take it for its
 * own, for it asks for 50 N s and knows neither mass nor size */
static void
listen_to (LrgFailureComponent *self,
           LrgDynamicsWorld    *dynamics)
{
	if (dynamics == self->dynamics)
		return;
	if (self->dynamics != NULL && self->hears != 0)
		g_signal_handler_disconnect (self->dynamics, self->hears);
	self->hears = 0;
	if (self->watches && self->dynamics != NULL)
		lrg_dyn_world_unwatch_coming (self->dynamics, (LrgDynMissedFunc) on_contact, self);
	self->watches = FALSE;
	g_array_set_size (self->blows, 0);
	g_set_object (&self->dynamics, dynamics);
	if (dynamics != NULL)
		self->hears = g_signal_connect (dynamics, "contact-added", G_CALLBACK (on_contact), self);
}

/* how fast things come is kept while two-sided blows want to know */
static void
watch_for (LrgFailureComponent *self,
           gboolean             on)
{
	if (on == self->watches || self->dynamics == NULL)
		return;
	self->watches = on;
	if (on)
		lrg_dyn_world_watch_coming (self->dynamics, (LrgDynMissedFunc) on_contact, self);
	else
		lrg_dyn_world_unwatch_coming (self->dynamics, (LrgDynMissedFunc) on_contact, self);
}

/* A blow both have a share in: this is the one of this thing.  Who breaks lets go of
 * what the solver held too much; a nail does that by itself. */
static void
take_shared (LrgFailureComponent *self,
             const Blow          *blow,
             LrgDynamicsWorld    *dynamics)
{
	const StrikeMeeting *both = &blow->both;
	const gfloat         none[3] = { 0.0f, 0.0f, 0.0f };
	gfloat               velocity[3] = { 0.0f, 0.0f, 0.0f };
	gfloat               point[3] = { blow->point[0], blow->point[1], blow->point[2] };

	if (dynamics != NULL)
		_lrg_strike_move_in (dynamics, self->bound, blow->way, both->depth, point);
	if (lrg_strike_is_broken (both->strike, both->side) && dynamics != NULL && is_on (self, LRG_FAILURE_PART_OUTCOMES) && is_on (self, LRG_FAILURE_PART_SCARS)
	    && !_lrg_failure_net_is_guest (lrg_component_get_world3d (LRG_COMPONENT (self))))
	{
		_lrg_strike_meeting_push (both, dynamics);
		(void) lrg_dynamics_world_get_linear_velocity (dynamics, self->bound, velocity, NULL);
	}
	if (dynamics != NULL)
		lrg_dyn_world_forget_coming (dynamics, both->bodies[0], both->bodies[1]);
	self->shared |= lrg_strike_is_broken (both->strike, both->side);
	_lrg_failure_component_set_carried (self, velocity);
	(void) _lrg_strike_put (self, both->strike, both->side, point, blow->way, blow->load.seed);
	_lrg_failure_component_set_carried (self, none);
}

/* The solver stopped what came as if the panel were a rock.  Where the panel gave way
 * the body goes on with what is left to it. */
static void
take_blows (LrgFailureComponent *self,
            LrgWorld3D          *world)
{
	guint i;
	guint k;

	for (i = 0; i < self->blows->len; i++)
	{
		Blow              blow = g_array_index (self->blows, Blow, i);
		LrgFailureMark   mark;
		LrgDynamicsWorld *dynamics = self->dynamics;
		gfloat           back[3];
		gdouble          push;

		if (blow.both.strike != NULL)
		{
			/* taken out: whoever hears of it may take the level apart */
			g_array_index (self->blows, Blow, i).both.strike = NULL;
			take_shared (self, &blow, dynamics);
			_lrg_strike_meeting_clear (&blow.both);
			if (lrg_component_get_world3d (LRG_COMPONENT (self)) != world || self->sheet == NULL)
				break;
			continue;
		}
		if (!lrg_failure_component_strike (self, &blow.load, blow.point, blow.way, &mark))
			continue;
		/* whoever heard of it may have taken the level apart */
		if (lrg_component_get_world3d (LRG_COMPONENT (self)) != world || self->sheet == NULL)
			break;
		if (!mark.through || dynamics == NULL || !is_on (self, LRG_FAILURE_PART_OUTCOMES) || !is_on (self, LRG_FAILURE_PART_SCARS))
			continue;
		push = blow.load.mass * (blow.load.speed - MIN (mark.speed_out, blow.load.speed));
		push = MAX (blow.impulse - push, 0.0);
		for (k = 0; k < 3; k++)
			back[k] = (gfloat) push * blow.way[k];
		(void) lrg_dynamics_world_apply_impulse (dynamics, blow.body, back, blow.point, NULL);
	}
	g_array_set_size (self->blows, 0);
}

static void
lrg_failure_component_fixed_update (LrgComponent *component,
                                    gfloat        delta)
{
	LrgFailureComponent *self = LRG_FAILURE_COMPONENT (component);
	LrgWorld3D          *world = lrg_component_get_world3d (component);
	LrgEntity3D         *entity = lrg_component_get_entity (component);
	LrgComponent        *body;
	/* a blow is told of, and who hears of it may take the thing away */
	g_autoptr(LrgFailureComponent) keep = g_object_ref (self);
	g_autoptr(GError)    error = NULL;
	guint                id = G_MAXUINT;
	gfloat               frame[16];

	if (world == NULL)
		return;
	self->clock += delta > 0.0f ? delta : 0.0;
	/* off: as if it were not there */
	if (!_lrg_failure_settings_any (rules_of (self)) && self->sheet == NULL)
		return;
	if (self->sheet == NULL && !lrg_failure_component_join (self, &error))
	{
		g_debug ("failure-panel3d: %s", error->message);
		return;
	}
	if (!self->arrived)
	{
		/* what a host said of it before it was there */
		self->arrived = TRUE;
		_lrg_failure_net_arrived (world, entity);
		if (self->sheet == NULL || lrg_component_get_world3d (component) != world)
			return;
	}
	look_up (self);
	_lrg_failure_sheet_set_guest (self->sheet, _lrg_failure_net_is_guest (world));
	sheet_matrix (self, frame);
	lrg_failure_sheet_set_transform (self->sheet, frame);
	/* the body one may hit */
	body = lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	if (body != NULL)
		id = lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body));
	else if ((body = lrg_entity3d_get_component (entity, LRG_TYPE_COLLIDER_COMPONENT3D)) != NULL)
		id = lrg_collider_component3d_get_body_id (LRG_COLLIDER_COMPONENT3D (body));
	if (id != self->bound)
		g_array_set_size (self->blows, 0);
	self->bound = id;
	listen_to (self, id != G_MAXUINT && _lrg_failure_settings_any (self->rules) ? lrg_world3d_ensure_physics (world) : NULL);
	if (_lrg_make_switch_changed (&self->striking, G_OBJECT (entity), "striking") || self->striking.on != self->watches)
		watch_for (self, self->striking.on && self->dynamics != NULL);
	take_blows (self, world);
	if (self->sheet == NULL || lrg_component_get_world3d (component) != world)
		return;
	{
		guint i;

		for (i = self->flights->len; i > 0; i--)
			if (g_array_index (self->flights, Flight, i - 1u).due <= self->clock)
			{
				fly_off (self, world, &g_array_index (self->flights, Flight, i - 1u), BEHIND);
				g_array_remove_index (self->flights, i - 1u);
			}
	}
	lighten (self);
	open_up (self);
	show (self);
	/* chunks begin where their body still is until the physics goes on */
	if (!self->burst)
		_lrg_failure_pieces_step (self->pieces, world, delta);
	self->burst = FALSE;
	while (self->clouds.length > 0 && ((Dust *) g_queue_peek_head (&self->clouds))->until < lrg_world3d_get_fixed_time (world))
	{
		Dust *dust = g_queue_pop_head (&self->clouds);

		if (lrg_entity3d_get_world (dust->entity) == world)
			(void) lrg_world3d_remove_entity (world, dust->entity);
		g_object_unref (dust->entity);
		g_free (dust);
	}
}

static void
drop_clouds (LrgFailureComponent *self,
             LrgWorld3D          *world)
{
	Dust *dust;

	while ((dust = g_queue_pop_head (&self->clouds)) != NULL)
	{
		if (world != NULL && lrg_entity3d_get_world (dust->entity) == world)
			(void) lrg_world3d_remove_entity (world, dust->entity);
		g_object_unref (dust->entity);
		g_free (dust);
	}
}

/* Its surface keeps what it is made of; the holes are gone with the sheet. */
static void
close_air (LrgFailureComponent *self)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent *surface = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_AIR_SURFACE_COMPONENT) : NULL;

	if (self->air != NULL && surface != NULL)
		lrg_air_surface_component_set_custom (LRG_AIR_SURFACE_COMPONENT (surface), self->air);
	g_clear_object (&self->air);
}

static void
lrg_failure_component_world_exited (LrgComponent *component,
                                    LrgWorld3D   *world)
{
	LrgFailureComponent *self = LRG_FAILURE_COMPONENT (component);

	if (self->sheet != NULL)
	{
		g_signal_handlers_disconnect_by_data (self->sheet, self);
		if (world != NULL && lrg_world3d_has_destruction (world))
		{
			LrgDestructionWorld *things = lrg_world3d_get_destruction (world);

			(void) lrg_destruction_world_remove (things, LRG_DESTRUCTIBLE (self->sheet));
		}
		/* somebody may hold it, or be in the middle of a hit on it */
		_lrg_failure_sheet_detach (self->sheet);
		g_clear_object (&self->sheet);
	}
	close_air (self);
	self->arrived = FALSE;
	listen_to (self, NULL);
	self->bound = G_MAXUINT;
	g_clear_pointer (&self->job, job_unref);
	/* the entity is as it was before */
	if (self->covered != NULL)
	{
		LrgMeshRendererComponent *looks = renderer_of (self);
		guint                     i;

		if (looks != NULL)
			lrg_mesh_renderer_component_set_mesh_data (looks, self->original);
		for (i = self->slots_from; looks != NULL && self->has_slots && i < self->slots_to; i++)
			lrg_mesh_renderer_component_set_slot_material (looks, i, NULL);
		self->has_slots = FALSE;
		self->covered = NULL;
	}
	if (self->changed_collider && lrg_component_get_entity (component) != NULL)
	{
		LrgComponent *collider = lrg_entity3d_get_component (lrg_component_get_entity (component), LRG_TYPE_COLLIDER_COMPONENT3D);

		if (collider != NULL)
		{
			lrg_component_set_enabled (collider, TRUE);
			lrg_collider_component3d_set_kind (LRG_COLLIDER_COMPONENT3D (collider), self->kind);
		}
	}
	self->changed_collider = FALSE;
	g_clear_pointer (&self->original, lrg_mesh_data_free);
	g_clear_pointer (&self->skin, _lrg_failure_skin_free);
	g_ptr_array_set_size (self->memos, 0);
	g_array_set_size (self->flights, 0);
	drop_clouds (self, world);
	_lrg_failure_pieces_clear (self->pieces, world);
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_failure_component_finalize (GObject *object)
{
	LrgFailureComponent *self = LRG_FAILURE_COMPONENT (object);

	if (self->sheet != NULL)
	{
		g_signal_handlers_disconnect_by_data (self->sheet, self);
		_lrg_failure_sheet_detach (self->sheet);
	}
	g_clear_object (&self->sheet);
	g_free (self->barren);
	listen_to (self, NULL);
	g_array_unref (self->blows);
	g_clear_object (&self->air);
	g_clear_pointer (&self->job, job_unref);
	g_clear_pointer (&self->original, lrg_mesh_data_free);
	g_clear_pointer (&self->skin, _lrg_failure_skin_free);
	g_array_unref (self->coats);
	g_array_unref (self->births);
	g_array_unref (self->flights);
	g_clear_object (&self->inside);
	g_ptr_array_unref (self->memos);
	drop_clouds (self, NULL);
	_lrg_failure_pieces_free (self->pieces);
	g_clear_pointer (&self->table, g_hash_table_unref);
	if (self->destroy != NULL)
		self->destroy (self->substance);
	g_clear_object (&self->made);
	g_clear_object (&self->own);
	g_clear_object (&self->rules);
	g_free (self->made_of);
	g_free (self->known_as);
	g_free (self->numbers);
	g_free (self->inside_color);
	g_free (self->crack_color);
	G_OBJECT_CLASS (lrg_failure_component_parent_class)->finalize (object);
}

static void
lrg_failure_component_get_property (GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgFailureComponent *self = LRG_FAILURE_COMPONENT (object);

	if (prop_id < PROP_MADE_OF)
	{
		g_object_get_property (G_OBJECT (self->own), pspec->name, value);
		return;
	}
	switch (prop_id)
	{
	case PROP_MADE_OF:
		g_value_set_string (value, self->made_of);
		break;
	case PROP_NUMBERS:
		g_value_set_string (value, self->numbers);
		break;
	case PROP_HELD:
		g_value_set_boolean (value, self->held);
		break;
	case PROP_BACKED:
		g_value_set_boolean (value, self->backed);
		break;
	case PROP_WALL:
		g_value_set_double (value, self->wall);
		break;
	case PROP_GRAIN:
		g_value_set_double (value, self->grain);
		break;
	case PROP_DETAIL:
		g_value_set_double (value, self->detail);
		break;
	case PROP_MAX_PIECES:
		g_value_set_uint (value, self->max_pieces);
		break;
	case PROP_INSIDE_COLOR:
		g_value_set_string (value, self->inside_color);
		break;
	case PROP_CRACK_COLOR:
		g_value_set_string (value, self->crack_color);
		break;
	case PROP_WAITS:
		g_value_set_boolean (value, self->waits);
		break;
	case PROP_UNFOLDS:
		g_value_set_boolean (value, self->unfolds);
		break;
	case PROP_INSIDE_MATERIAL:
		g_value_set_object (value, self->inside);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_failure_component_set_property (GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgFailureComponent *self = LRG_FAILURE_COMPONENT (object);

	if (prop_id < PROP_MADE_OF)
	{
		g_object_set_property (G_OBJECT (self->own), pspec->name, value);
		return;
	}
	switch (prop_id)
	{
	case PROP_MADE_OF:
		g_free (self->made_of);
		self->made_of = g_value_dup_string (value);
		break;
	case PROP_NUMBERS:
		g_free (self->numbers);
		self->numbers = g_value_dup_string (value);
		g_clear_pointer (&self->table, g_hash_table_unref);
		self->table = read_numbers (self->numbers);
		break;
	case PROP_HELD:
		self->held = g_value_get_boolean (value);
		break;
	case PROP_BACKED:
		self->backed = g_value_get_boolean (value);
		break;
	case PROP_WALL:
		self->wall = g_value_get_double (value);
		break;
	case PROP_GRAIN:
		self->grain = g_value_get_double (value);
		break;
	case PROP_DETAIL:
		self->detail = g_value_get_double (value);
		break;
	case PROP_MAX_PIECES:
		self->max_pieces = g_value_get_uint (value);
		break;
	case PROP_INSIDE_COLOR:
		g_free (self->inside_color);
		self->inside_color = g_value_dup_string (value);
		break;
	case PROP_CRACK_COLOR:
		g_free (self->crack_color);
		self->crack_color = g_value_dup_string (value);
		break;
	case PROP_WAITS:
		self->waits = g_value_get_boolean (value);
		break;
	case PROP_UNFOLDS:
		self->unfolds = g_value_get_boolean (value);
		break;
	case PROP_INSIDE_MATERIAL:
		g_set_object (&self->inside, g_value_get_object (value));
		self->has_slots = FALSE;
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
	if (self->sheet != NULL && (prop_id == PROP_HELD || prop_id == PROP_BACKED || prop_id == PROP_GRAIN))
		lrg_failure_sheet_set_support (self->sheet, self->held, self->backed, self->grain * G_PI / 180.0);
}

static void
lrg_failure_component_class_init (LrgFailureComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_failure_component_finalize;
	object_class->get_property = lrg_failure_component_get_property;
	object_class->set_property = lrg_failure_component_set_property;
	component_class->fixed_update = lrg_failure_component_fixed_update;
	component_class->world_exited = lrg_failure_component_world_exited;

	/**
	 * LrgFailureComponent:made-of:
	 *
	 * The name of a material of the library, "pine", or the layers of a panel from its
	 * front to its back, "plaster 12 mm, brick, air 40 mm, wool 60 mm": who says no
	 * thickness fills the rest.  The front is where the thin axis of the cube points.
	 * Without it, it is what the `weight3d` of the entity is made of
	 * (#LrgWeightComponent:made-of), whose layers go from the outside in and so come on
	 * both sides.  From `weight3d` come its temperature, its wetness and what rust and fire
	 * took too.  It is read when the thing joins its level.
	 *
	 * Since: 0.38
	 */
	properties[PROP_MADE_OF] = g_param_spec_string ("made-of", NULL, "Name of the material it is made of", NULL, rw);
	/**
	 * LrgFailureComponent:numbers:
	 *
	 * Numbers of what it is made of, by name and in SI units: "density 2500,
	 * stiffness 7e10, tensile-strength 4.5e7, ...".  They count before those of
	 * #LrgFailureComponent:made-of, or do without it.  The names are the common ones of
	 * materials; ways to fail of the game may ask for others.
	 *
	 * Since: 0.38
	 */
	properties[PROP_NUMBERS] = g_param_spec_string ("numbers", NULL, "What it is made of: names and numbers in SI units", NULL, rw);
	/**
	 * LrgFailureComponent:held:
	 *
	 * Whether its edges are held fast; otherwise they lie on something.
	 *
	 * Since: 0.38
	 */
	properties[PROP_HELD] = g_param_spec_boolean ("held", NULL, "Whether its edges are held fast", TRUE, rw);
	/**
	 * LrgFailureComponent:backed:
	 *
	 * Whether something solid is right behind it.
	 *
	 * Since: 0.38
	 */
	properties[PROP_BACKED] = g_param_spec_boolean ("backed", NULL, "Whether something solid is right behind it", FALSE, rw);
	/**
	 * LrgFailureComponent:wall:
	 *
	 * Metres of wall of a shape that is not a panel and has nothing in it: a barrel, a
	 * car, a bottle; 0: as #LrgFailureComponent:made-of says ("steel 0.8 mm" is a wall,
	 * "oak" is solid).
	 *
	 * Since: 0.38
	 */
	properties[PROP_WALL] = g_param_spec_double ("wall", NULL, "Metres of wall of what has nothing in it", 0.0, 100.0, 0.0, rw);
	/**
	 * LrgFailureComponent:grain:
	 *
	 * Where its grain runs, in degrees from the first of its two broad axes to the
	 * second (x to y for a panel that is thin along z).
	 *
	 * Since: 0.38
	 */
	properties[PROP_GRAIN] = g_param_spec_double ("grain", NULL, "Where its grain runs, in degrees", -360.0, 360.0, 0.0, rw);
	/**
	 * LrgFailureComponent:detail:
	 *
	 * How fine its scars are drawn: 1 is right for a camera a metre away.
	 *
	 * Since: 0.38
	 */
	properties[PROP_DETAIL] = g_param_spec_double ("detail", NULL, "How fine its scars are drawn", 0.05, 4.0, 1.0, rw);
	/**
	 * LrgFailureComponent:max-pieces:
	 *
	 * Most pieces of it that fly and lie about; the oldest go first.
	 *
	 * Since: 0.38
	 */
	properties[PROP_MAX_PIECES] = g_param_spec_uint ("max-pieces", NULL, "Most pieces that fly and lie about", 0, 4096, 120, rw);
	/**
	 * LrgFailureComponent:inside-color:
	 *
	 * What a break lays open, "#rrggbb"; without it the colour of the panel, lighter.
	 *
	 * Since: 0.38
	 */
	properties[PROP_INSIDE_COLOR] = g_param_spec_string ("inside-color", NULL, "Colour of what a break lays open", NULL, rw);
	/**
	 * LrgFailureComponent:crack-color:
	 *
	 * Of cracks, "#rrggbb"; without it white in what is like glass and dark in what is
	 * like stone.
	 *
	 * Since: 0.38
	 */
	properties[PROP_CRACK_COLOR] = g_param_spec_string ("crack-color", NULL, "Colour of cracks", NULL, rw);
	/**
	 * LrgFailureComponent:waits:
	 *
	 * Whether a scar is seen in the step it is made in.  Without it a thread makes the
	 * mesh and it is seen when that is done, a frame or some later; films wait.  What
	 * bodies and air meet does not depend on it.
	 *
	 * Since: 0.38
	 */
	properties[PROP_WAITS] = g_param_spec_boolean ("waits", NULL, "Whether scars are seen at once", FALSE, rw);
	/**
	 * LrgFailureComponent:unfolds:
	 *
	 * Whether a scar comes about in the time it takes: cracks run at their speed, a sheet
	 * bulges before it opens, rubber swings back.  All of it is over within some
	 * thousandths of a second, so it is for slow motion alone; what happens is the same,
	 * and known at once.
	 *
	 * Since: 0.38
	 */
	properties[PROP_UNFOLDS] = g_param_spec_boolean ("unfolds", NULL, "Whether scars come about in the time they take", FALSE, rw);
	/**
	 * LrgFailureComponent:inside-material:
	 *
	 * The look of what a break lays open; without one a plain one of its colour.  The
	 * texture repeats every half metre.
	 *
	 * Since: 0.38
	 */
	properties[PROP_INSIDE_MATERIAL] = g_param_spec_object ("inside-material", NULL, "Look of what a break lays open", LRG_TYPE_MATERIAL, rw);
	/* The switches "outcomes", "scars", "through", "splinters" and "dust", the factors
	 * "strength", "splinter-amount" and "dust-amount", and "constants": see
	 * LrgFailureSettings. */
	_lrg_failure_settings_install (object_class, PROP_SETTINGS);
	{
		guint i;

		for (i = PROP_MADE_OF; i < N_PROPS; i++)
			g_object_class_install_property (object_class, i, properties[i]);
	}

	/**
	 * LrgFailureComponent::struck:
	 * @component: the component
	 * @mark: what happened
	 * @point: (type gpointer): three floats: where, in the world
	 * @direction: (type gpointer): three floats: the flight, a unit vector
	 *
	 * Something left a trace.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_STRUCK] = g_signal_new ("struck", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3,
	                                       LRG_TYPE_FAILURE_MARK | G_SIGNAL_TYPE_STATIC_SCOPE, G_TYPE_POINTER, G_TYPE_POINTER);
}

static void
lrg_failure_component_init (LrgFailureComponent *self)
{
	self->held = TRUE;
	self->detail = 1.0;
	self->max_pieces = 120;
	self->own = lrg_failure_settings_new ();
	self->bound = G_MAXUINT;
	self->pieces = _lrg_failure_pieces_new ();
	self->blows = g_array_new (FALSE, FALSE, sizeof (Blow));
	g_array_set_clear_func (self->blows, blow_clear);
	self->coats = g_array_new (FALSE, TRUE, sizeof (FailureCoat));
	self->births = g_array_new (FALSE, TRUE, sizeof (gdouble));
	self->flights = g_array_new (FALSE, FALSE, sizeof (Flight));
	g_array_set_clear_func (self->flights, flight_clear);
	self->memos = g_ptr_array_new_with_free_func ((GDestroyNotify) _lrg_failure_memo_free);
	g_array_set_clear_func (self->coats, clear_coat);
	g_queue_init (&self->clouds);
}

/* A thing that has no panel of its own gets one when it is switched on for everything:
 * called by who knows what it is made of. */
void
_lrg_failure_component_take_part (LrgEntity3D         *entity,
                                  LrgFailureSettings **known)
{
	LrgFailureSettings *now = _lrg_failure_settings_find (entity, NULL, *known);

	if (now == *known)
	{
		g_object_unref (now);
		return;
	}
	g_set_object (known, now);
	g_object_unref (now);
	if (!_lrg_failure_settings_any (*known) || !lrg_failure_settings_is_on (*known, LRG_FAILURE_PART_EVERYTHING)
	    || lrg_entity3d_get_component (entity, LRG_TYPE_FAILURE_COMPONENT) != NULL
	    || lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT) == NULL)
		return;
	{
		g_autoptr(LrgFailureComponent) panel = lrg_failure_component_new (NULL);

		lrg_entity3d_add_component (entity, LRG_COMPONENT (panel));
	}
}

LrgFailureComponent *
lrg_failure_component_new (const gchar *made_of)
{
	return g_object_new (LRG_TYPE_FAILURE_COMPONENT, "made-of", made_of, NULL);
}

void
lrg_failure_component_set_substance (LrgFailureComponent *self,
                                     LrgSubstanceAskFunc  ask,
                                     gpointer             substance,
                                     GDestroyNotify       destroy)
{
	GDestroyNotify old;
	gpointer       data;

	g_return_if_fail (LRG_IS_FAILURE_COMPONENT (self));
	old = self->destroy;
	data = self->substance;
	self->ask = ask;
	self->substance = substance;
	self->destroy = destroy;
	if (old != NULL)
		old (data);
}

LrgFailureSheet *
lrg_failure_component_get_sheet (LrgFailureComponent *self)
{
	g_return_val_if_fail (LRG_IS_FAILURE_COMPONENT (self), NULL);
	return self->sheet;
}

/* What a bullet left in the thing goes to what else on it can give way: a car body dents,
 * the chunks of a wall that can fall lose of what holds them.  Blows and blasts reach
 * those by themselves. */
static void
hand_on (LrgFailureComponent  *self,
         const LrgFailureMark *mark,
         const gfloat         *point,
         const gfloat         *direction)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent *dents = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_DEFORMABLE_COMPONENT) : NULL;
	LrgComponent *chunks = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_DESTRUCTIBLE_MESH_COMPONENT) : NULL;
	LrgComponent *whole = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_DESTRUCTIBLE_COMPONENT) : NULL;
	const gdouble at[3] = { point[0], point[1], point[2] };
	const gdouble way[3] = { direction[0], direction[1], direction[2] };

	if (!is_on (self, LRG_FAILURE_PART_SCARS))
		return;
	if (dents != NULL && mark->dent_depth > 0.0)
	{
		LrgDeformableMesh *mesh = lrg_deformable_component_get_deformable (LRG_DEFORMABLE_COMPONENT (dents));

		if (mesh != NULL)
			(void) lrg_deformable_mesh_dent (mesh, at, way, mark->dent_radius, mark->dent_depth);
	}
	if (chunks != NULL && mark->energy_layer > 0.0)
	{
		LrgDestructibleMesh *mesh = lrg_destructible_mesh_component_get_destructible (LRG_DESTRUCTIBLE_MESH_COMPONENT (chunks));

		if (mesh != NULL)
		{
			/* mass and speed of what has the energy that stayed in it */
			g_autoptr(LrgDamageEvent) event = lrg_damage_event_new_projectile (at, way, 2.0 * mark->energy_layer / 1e4, 100.0, 0.03, 0.12);
			LrgDamageResult           result;

			if (event != NULL)
			{
				guint k;

				for (k = 0; k < 3; k++)
					event->position[k] -= 0.05 * way[k];
				lrg_damage_result_init (&result, lrg_destructible_get_state (LRG_DESTRUCTIBLE (mesh)));
				(void) lrg_destructible_apply_damage (LRG_DESTRUCTIBLE (mesh), event, &result, NULL);
			}
		}
	}
	/* glass that bursts by its numbers bursts by its chunks */
	if (whole != NULL && mark->way == LRG_FAILURE_WAY_SHATTER && mark->through)
	{
		const gfloat push[3] = { (gfloat) mark->push * direction[0], (gfloat) mark->push * direction[1], (gfloat) mark->push * direction[2] };

		(void) lrg_destructible_component_fracture (LRG_DESTRUCTIBLE_COMPONENT (whole), point, push, NULL);
	}
}

gboolean
lrg_failure_component_strike (LrgFailureComponent *self,
                              const LrgLoad       *load,
                              const gfloat        *point,
                              const gfloat        *direction,
                              LrgFailureMark      *mark)
{
	g_autoptr(LrgFailureComponent) keep = NULL;
	gfloat  frame[16];
	gdouble at[3];
	gdouble way[3];
	guint   k;

	g_return_val_if_fail (LRG_IS_FAILURE_COMPONENT (self) && load != NULL && point != NULL && direction != NULL, FALSE);
	if (mark != NULL)
		memset (mark, 0, sizeof *mark);
	if (!_lrg_failure_settings_any (rules_of (self)))
		return FALSE;
	if (self->sheet == NULL && !lrg_failure_component_join (self, NULL))
		return FALSE;
	look_up (self);
	_lrg_failure_sheet_set_guest (self->sheet, _lrg_failure_net_is_guest (lrg_component_get_world3d (LRG_COMPONENT (self))));
	sheet_matrix (self, frame);
	for (k = 0; k < 3; k++)
	{
		at[k] = frame[4 * k] * (point[0] - frame[12]) + frame[4 * k + 1] * (point[1] - frame[13]) + frame[4 * k + 2] * (point[2] - frame[14]);
		way[k] = frame[4 * k] * direction[0] + frame[4 * k + 1] * direction[1] + frame[4 * k + 2] * direction[2];
	}
	/* whoever hears of it may take the thing away */
	keep = g_object_ref (self);
	{
		LrgFailureSheet *sheet = self->sheet;
		LrgFailureMark   own;
		LrgLoad          turned = *load;
		gboolean         struck;

		for (k = 0; k < 3 && load->yaw > 0.0; k++)
			turned.axis[k] = frame[4 * k] * load->axis[0] + frame[4 * k + 1] * load->axis[1] + frame[4 * k + 2] * load->axis[2];
		struck = lrg_failure_sheet_strike (sheet, load->yaw > 0.0 ? &turned : load, at, way, &own);
		if (struck && self->sheet == sheet && load->kind == LRG_LOAD_PROJECTILE && !_lrg_failure_net_is_guest (lrg_component_get_world3d (LRG_COMPONENT (self))))
			hand_on (self, &own, point, direction);
		if (mark != NULL)
			*mark = own;
		return struck;
	}
}

gboolean
_lrg_failure_component_graze (LrgFailureComponent *self,
                              const LrgLoad       *load,
                              const gfloat        *point,
                              const gfloat        *normal,
                              const gdouble       *line,
                              gdouble              deep)
{
	/* whoever hears of it may take the thing away */
	g_autoptr(LrgFailureComponent) keep = g_object_ref (self);
	g_autoptr(LrgFailureSheet)     sheet = NULL;
	const gboolean guest = _lrg_failure_net_is_guest (lrg_component_get_world3d (LRG_COMPONENT (self)));
	LrgFailureMark mark;
	gfloat         frame[16];
	gdouble        at[3];
	gdouble        way[3];
	gdouble        slide[3];
	guint          k;

	if (!_lrg_failure_settings_any (rules_of (self)) || (self->sheet == NULL && !lrg_failure_component_join (self, NULL)))
		return FALSE;
	look_up (self);
	sheet_matrix (self, frame);
	for (k = 0; k < 3; k++)
	{
		const gfloat *axis = frame + 4 * k;

		at[k] = axis[0] * (point[0] - frame[12]) + axis[1] * (point[1] - frame[13]) + axis[2] * (point[2] - frame[14]);
		way[k] = -(axis[0] * normal[0] + axis[1] * normal[1] + axis[2] * normal[2]);
		slide[k] = line != NULL ? axis[0] * line[0] + axis[1] * line[1] + axis[2] * line[2] : 0.0;
	}
	/* a guest only reckons */
	sheet = g_object_ref (self->sheet);
	_lrg_failure_sheet_set_guest (sheet, guest || line == NULL);
	_lrg_failure_sheet_set_slide (sheet, line != NULL ? slide : NULL, deep);
	(void) lrg_failure_sheet_strike (sheet, load, at, way, &mark);
	_lrg_failure_sheet_set_slide (sheet, NULL, 0.0);
	_lrg_failure_sheet_set_guest (sheet, guest);
	return mark.through;
}

guint
lrg_failure_component_get_n_pieces (LrgFailureComponent *self)
{
	g_return_val_if_fail (LRG_IS_FAILURE_COMPONENT (self), 0);
	return _lrg_failure_pieces_get_count (self->pieces);
}
