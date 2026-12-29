/* lrg-cushion-component.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCushionComponent: a cover with something in it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../air/lrg-air-flow-component.h"
#include "../lrg-log.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../scene/lrg-mesh-data.h"
#include "../substance/lrg-fastened.h"
#include "../substance/lrg-substance-parts.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "lrg-cushion-component.h"
#include "lrg-soft-holder-private.h"
#include "lrg-soft-private.h"

struct _LrgCushionComponent
{
	LrgComponent parent_instance;

	gchar       *shape;
	gfloat       size[3];
	gfloat       cell;
	gchar       *cover;
	gfloat       cover_thickness, seam;
	gchar       *filling;
	gfloat       mass;
	gchar       *layers;
	gchar       *spring_material;
	gfloat       wire, coil_width, turns, density;

	guint        ripped;
	LrgSoftFluff *fluff;
	LrgEntity3D *flock;             /* that shows it; the world has it */
	LrgEntity3D *slits;             /* that shows what is open; the world has it */
	GArray      *slit_corners;      /* guint32, _lrg_soft_body_find_slits () */
	GArray      *slit_shares;       /* gfloat */
	guint        slits_seen;        /* what ripped until then */
	gdouble      slits_long;
	gboolean     sounds;
	SoftHolder   holder;
};

static void lrg_cushion_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgCushionComponent, lrg_cushion_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_cushion_component_saveable_init))

enum
{
	PROP_0,
	PROP_SHAPE,
	PROP_SIZE_X,
	PROP_SIZE_Y,
	PROP_SIZE_Z,
	PROP_CELL,
	PROP_COVER,
	PROP_COVER_THICKNESS,
	PROP_SEAM,
	PROP_FILLING,
	PROP_MASS,
	PROP_LAYERS,
	PROP_SPRING_MATERIAL,
	PROP_WIRE,
	PROP_COIL_WIDTH,
	PROP_TURNS,
	PROP_SPRINGS_BY_AREA,
	PROP_HELD,
	PROP_SOUNDS,
	PROP_LOAD,
	PROP_FLAT,
	PROP_WORN,
	PROP_HOLE,
	PROP_WEIGHT,
	PROP_WARMTH,
	PROP_SPILLED,
	N_PROPS
};

enum
{
	SIGNAL_RIPPED,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

#define PIECE     (4e-5)          /* kg that one flock stands for that is drawn */
#define FULL_PUSH (100.0)         /* Pa in a pillow that is filled until it is full: a guess */

/* ==== what is in it ==== */

/* N/m of a lockstitch */
static gdouble
find_seam (const LrgStuff *cloth,
           gdouble         thickness)
{
	g_autoptr(LrgFastening) seam = lrg_fastening_new ("seam");
	g_autoptr(LrgFastened)  sewn = lrg_fastened_new (seam, cloth, thickness, cloth, thickness);
	const gdouble           bears = lrg_fastened_get_strength (sewn, TRUE) / 0.1;       /* of 10 cm */

	return isfinite (bears) && bears > 0.0 ? bears : 0.0;
}

static LrgSoftFilling *
make_filling (LrgCushionComponent *self,
              const gchar         *name,
              gdouble              mass,
              gdouble              volume)
{
	g_autoptr(LrgStuff) stuff = lrg_stuff_find (name);
	gdouble             loft;

	if (stuff == NULL)
	{
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "nobody knows the filling \"%s\"", name);
		return NULL;
	}
	loft = lrg_stuff_ask (stuff, "loft");
	if (mass <= 0.0)
		mass = isfinite (loft) && loft > 0.0 ? volume * lrg_det_pow (FULL_PUSH / 14.8 + 0.2, 1.0 / lrg_stuff_ask_or (stuff, "loft-power", 3.0)) / loft :
		                                       volume * lrg_stuff_ask_or (stuff, "density", 30.0);
	return lrg_soft_filling_new (stuff, mass);
}

static void
fill (LrgCushionComponent *self,
      LrgSoftBody         *body)
{
	const gdouble    volume = lrg_soft_body_get_volume (body);
	g_auto(GStrv)    parts = self->layers != NULL && *self->layers != '\0' ? g_strsplit_set (self->layers, ",;", 16) : NULL;
	gdouble          left = self->size[1];
	guint            i, open = 0;

	if (parts == NULL)
	{
		g_autoptr(LrgSoftFilling) one = self->filling != NULL && *self->filling != '\0' ? make_filling (self, self->filling, self->mass, volume) : NULL;

		if (one != NULL)
			(void) lrg_soft_body_add_filling (body, one, 0.0);
		return;
	}
	for (i = 0; parts[i] != NULL; i++)
	{
		const gchar *at = strrchr (g_strstrip (parts[i]), ' ');
		const gdouble high = at != NULL ? g_ascii_strtod (at + 1, NULL) : 0.0;

		left -= high > 0.0 ? high : 0.0;
		open += high > 0.0 ? 0u : 1u;
	}
	for (i = 0; parts[i] != NULL; i++)
	{
		gchar                     *at = strrchr (parts[i], ' ');
		gdouble                    high = at != NULL ? g_ascii_strtod (at + 1, NULL) : 0.0;
		g_autoptr(LrgSoftFilling)  layer = NULL;

		if (*parts[i] == '\0')
			continue;
		if (at != NULL && high > 0.0)
			*at = '\0';
		g_strchomp (parts[i]);
		if (high <= 0.0)
			high = MAX (left, 0.005) / MAX (open, 1u);
		if (g_strcmp0 (parts[i], "springs") == 0)
		{
			g_autoptr(LrgStuff) steel = lrg_stuff_find (self->spring_material != NULL && *self->spring_material != '\0' ? self->spring_material : "hard-steel");
			const guint         n = (guint) MAX (self->density * self->size[0] * self->size[2] + 0.5f, 1.0f);

			layer = steel != NULL ? lrg_soft_filling_new_springs (steel, self->wire, self->coil_width, self->turns, high, n) : NULL;
		}
		else
			layer = make_filling (self, parts[i], 0.0, volume * high / self->size[1]);
		if (layer == NULL || !lrg_soft_body_add_filling (body, layer, high))
			lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "a cushion cannot have the layer \"%s\"", parts[i]);
	}
}

static gdouble
find_flat (LrgCushionComponent *self,
           gboolean             worn)
{
	gdouble most = 0.0;
	guint   i;

	for (i = 0; i < lrg_soft_body_get_n_fillings (self->holder.body); i++)
	{
		LrgSoftFilling *filling = lrg_soft_body_get_filling (self->holder.body, i);

		most = MAX (most, worn ? lrg_soft_filling_get_worn (filling) : lrg_soft_filling_get_flat (filling));
	}
	return most;
}

/* ==== what comes out of it ==== */

static void
hide_flock (LrgCushionComponent *self)
{
	LrgEntity3D *gone = self->flock;

	/* a level that is cleared may have taken it already: then this is NULL */
	g_clear_weak_pointer (&self->flock);
	if (gone != NULL && self->holder.bodies.world != NULL)
		(void) lrg_world3d_remove_entity (self->holder.bodies.world, gone);
}

static void
hide_slits (LrgCushionComponent *self)
{
	LrgEntity3D *gone = self->slits;

	/* a level that is cleared may have taken it already: then this is NULL */
	g_clear_weak_pointer (&self->slits);
	if (gone != NULL && self->holder.bodies.world != NULL)
		(void) lrg_world3d_remove_entity (self->holder.bodies.world, gone);
	self->slits_long = 0.0;
}

static void
ensure_fluff (LrgCushionComponent *self,
              const LrgStuff      *stuff)
{
	const gdouble loft = lrg_stuff_ask_or (stuff, "loft", 0.1);

	if (self->fluff == NULL)
		/* what is loftier falls slower: down with 0.3 m/s, cotton with some 0.8; a guess */
		self->fluff = lrg_soft_fluff_new (PIECE, 0.3 * sqrt (0.4 / CLAMP (loft, 0.01, 1.0)));
}

static void
shed (LrgCushionComponent *self,
      LrgDynamicsWorld    *physics,
      gdouble              dt)
{
	LrgSoftBody *body = self->holder.body;
	gfloat       place[3], way[3];
	guint        index, ripped, k;
	gdouble      length;
	const gdouble mass = lrg_soft_body_take_spilled (body, &index, place, way);

	if (mass > 0.0)
	{
		ensure_fluff (self, lrg_soft_filling_get_stuff (lrg_soft_body_get_filling (body, index)));
		for (k = 0; k < 3; k++)
			place[k] += 0.03f * way[k];
		/* shaken out it flies further than when it trickles */
		for (k = 0; k < 3; k++)
			way[k] = way[k] * (mass > 0.005 ? 1.6f : 0.5f) + (k == 1u ? 0.3f : 0.0f);
		lrg_soft_fluff_add (self->fluff, mass, place, way, mass > 0.005 ? 0.12 : 0.04);
	}
	if (self->fluff != NULL)
		lrg_soft_fluff_step (self->fluff, dt, _lrg_soft_level_blow, self->holder.bodies.world, physics);
	length = lrg_soft_body_get_hole (body, &ripped);
	if (ripped > self->ripped)
	{
		self->ripped = ripped;
		g_signal_emit (self, signals[SIGNAL_RIPPED], 0, length);
	}
}

/* Each piece: two small bent leaves, crosswise. */
static LrgMeshData *
draw_pieces (LrgSoftFluff *fluff)
{
	static const gfloat leaf[6][3] = { { -0.011f, 0.002f, -0.004f }, { 0.0f, 0.0f, -0.006f }, { 0.012f, 0.003f, 0.0f }, { 0.0f, 0.0f, 0.006f }, { -0.011f, 0.002f, 0.004f }, { -0.014f, 0.004f, 0.0f } };
	static const guint32 faces[12] = { 0, 1, 5, 1, 3, 5, 3, 4, 5, 1, 2, 3 };
	guint                n, i, s, c, k;
	const gfloat        *at = lrg_soft_fluff_get_points (fluff, &n);
	g_autoptr(GArray)    points = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)    normals = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)    corners = g_array_new (FALSE, FALSE, sizeof (guint32));
	LrgMeshData         *mesh = lrg_mesh_data_new ();

	for (i = 0; i < n / 3u; i++)
	{
		gfloat  turn[4];
		gdouble q[4];

		(void) lrg_soft_fluff_get_turn (fluff, i, turn);
		for (k = 0; k < 4; k++)
			q[k] = turn[k];
		for (s = 0; s < 2; s++)
		{
			const guint32 first = points->len / 3u;

			for (c = 0; c < 6; c++)
			{
				const gdouble own[3] = { s == 0 ? leaf[c][0] : leaf[c][2], leaf[c][1] + 0.002 * s, s == 0 ? leaf[c][2] : leaf[c][0] }, up[3] = { 0.0, 1.0, 0.0 };
				gdouble       p[3], u[3];

				soft_quat_apply (q, own, p);
				soft_quat_apply (q, up, u);
				for (k = 0; k < 3; k++)
				{
					const gfloat x = at[3 * i + k] + (gfloat) p[k];

					g_array_append_val (points, x);
				}
				for (k = 0; k < 3; k++)
				{
					const gfloat x = (gfloat) u[k];

					g_array_append_val (normals, x);
				}
			}
			/* from both sides */
			for (c = 0; c < 12; c++)
			{
				const guint32 one = first + faces[c];

				g_array_append_val (corners, one);
			}
			for (c = 0; c < 12; c++)
			{
				const guint32 one = first + faces[11u - c];

				g_array_append_val (corners, one);
			}
		}
	}
	if (points->len > 0)
	{
		(void) lrg_mesh_data_set_positions (mesh, (const gfloat *) (gpointer) points->data, points->len);
		(void) lrg_mesh_data_set_normals (mesh, (const gfloat *) (gpointer) normals->data, normals->len);
		(void) lrg_mesh_data_set_indices (mesh, (const guint32 *) (gpointer) corners->data, corners->len);
	}
	return mesh;
}

static void
draw_flock (LrgCushionComponent *self)
{
	g_autoptr(LrgMeshData) mesh = NULL;
	gdouble                flying;
	guint                  n;

	if (self->fluff == NULL || self->holder.bodies.world == NULL)
		return;
	(void) lrg_soft_fluff_get_mass (self->fluff, &flying);
	(void) lrg_soft_fluff_get_points (self->fluff, &n);
	if (n == 0)
	{
		hide_flock (self);
		return;
	}
	if (self->flock == NULL)
	{
		g_autoptr(LrgEntity3D)               entity = lrg_entity3d_new_with_name ("fluff");
		g_autoptr(LrgMeshRendererComponent)  renderer = lrg_mesh_renderer_component_new ();

		(void) lrg_entity3d_add_component (entity, LRG_COMPONENT (renderer));
		lrg_world3d_add_entity (self->holder.bodies.world, entity);
		g_set_weak_pointer (&self->flock, entity);       /* the world holds it */
	}
	else if (flying <= 0.0 && self->holder.tick % 32u != 0)
		return;
	mesh = draw_pieces (self->fluff);
	lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (self->flock, LRG_TYPE_MESH_RENDERER_COMPONENT)), mesh);
}

/* An open slit is a dark lens on the cover, as wide as what trickles out of it goes by. */
static void
draw_slits (LrgCushionComponent *self)
{
	const gfloat           lifted = 0.0025f;       /* m: so that the bent cover does not hide it */
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autofree gfloat     *at = NULL, *normals = NULL;
	g_autoptr(GArray)      faces = NULL;
	const gfloat          *points, *ups;
	gdouble                length;
	guint                  ripped, n, i, k, c, h;

	if (self->holder.body == NULL || self->holder.bodies.world == NULL)
		return;
	length = lrg_soft_body_get_hole (self->holder.body, &ripped);
	if (length <= 0.0)
	{
		if (self->slits != NULL)
			hide_slits (self);
		return;
	}
	if (self->slits == NULL || ripped != self->slits_seen || length != self->slits_long)
	{
		if (self->slit_corners == NULL)
		{
			self->slit_corners = g_array_new (FALSE, FALSE, sizeof (guint32));
			self->slit_shares = g_array_new (FALSE, FALSE, sizeof (gfloat));
		}
		(void) _lrg_soft_body_find_slits (self->holder.body, self->slit_corners, self->slit_shares);
		self->slits_seen = ripped;
		self->slits_long = length;
	}
	else if (lrg_soft_thing_is_asleep (LRG_SOFT_THING (self->holder.body)))
		return;
	if (self->slits == NULL)
	{
		g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new_with_name ("slits");
		g_autoptr(LrgMeshRendererComponent) renderer = lrg_mesh_renderer_component_new ();

		g_object_set (renderer, "color-r", 0.03f, "color-g", 0.028f, "color-b", 0.026f, "roughness", 1.0f, NULL);
		(void) lrg_entity3d_add_component (entity, LRG_COMPONENT (renderer));
		lrg_world3d_add_entity (self->holder.bodies.world, entity);
		g_set_weak_pointer (&self->slits, entity);
	}
	points = lrg_soft_thing_get_points (LRG_SOFT_THING (self->holder.body), NULL);
	ups = lrg_soft_body_get_normals (self->holder.body, NULL);
	n = self->slit_corners->len / 3u;
	at = g_new0 (gfloat, 3 * (gsize) n);
	normals = g_new0 (gfloat, 3 * (gsize) n);
	faces = g_array_new (FALSE, FALSE, sizeof (guint32));
	for (i = 0; i < n; i++)
	{
		for (c = 0; c < 3; c++)
			for (k = 0; k < 3; k++)
			{
				const guint32 corner = g_array_index (self->slit_corners, guint32, 3 * i + c);
				const gfloat  share = g_array_index (self->slit_shares, gfloat, 3 * i + c);

				normals[3 * i + k] += share * ups[3 * corner + k];
				at[3 * i + k] += share * points[3 * corner + k];
			}
		for (k = 0; k < 3; k++)
			at[3 * i + k] += lifted * normals[3 * i + k];
	}
	for (h = 0; h + SOFT_SLIT < n; h += SOFT_SLIT)
		for (i = 0; i + 1u < SOFT_SLIT && (h / SOFT_SLIT + 1u) % SOFT_ACROSS != 0; i++)
		{
			const guint32 a = h + i, b = a + 1u, d = a + SOFT_SLIT, e = d + 1u;
			/* from both sides: which one is outside goes by the cover */
			const guint32 own[12] = { a, b, e, a, e, d, a, e, b, a, d, e };

			g_array_append_vals (faces, own, 12);
		}
	mesh = lrg_mesh_data_new ();
	(void) lrg_mesh_data_set_positions (mesh, at, 3 * n);
	(void) lrg_mesh_data_set_normals (mesh, normals, 3 * n);
	(void) lrg_mesh_data_set_indices (mesh, (const guint32 *) (gpointer) faces->data, faces->len);
	lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (self->slits, LRG_TYPE_MESH_RENDERER_COMPONENT)), mesh);
}

static void
write_more (LrgComponent   *component,
            LrgStateBuffer *buffer)
{
	LrgCushionComponent *self = LRG_CUSHION_COMPONENT (component);

	lrg_state_buffer_write_boolean (buffer, self->fluff != NULL);
	if (self->fluff != NULL)
		lrg_soft_fluff_save_state (self->fluff, buffer);
}

static gboolean
read_more (LrgComponent   *component,
           LrgStateBuffer *buffer)
{
	LrgCushionComponent *self = LRG_CUSHION_COMPONENT (component);

	/* what ripped before is no news */
	(void) lrg_soft_body_get_hole (self->holder.body, &self->ripped);
	if (lrg_state_buffer_get_remaining (buffer) < 1u)
		return FALSE;
	if (!lrg_state_buffer_read_boolean (buffer))
	{
		g_clear_object (&self->fluff);
		return TRUE;
	}
	if (self->fluff == NULL)
		self->fluff = lrg_soft_fluff_new (PIECE, 0.3);
	return lrg_soft_fluff_load_state (self->fluff, buffer, NULL);
}

LrgSoftFluff *
lrg_cushion_component_get_fluff (LrgCushionComponent *self)
{
	g_return_val_if_fail (LRG_IS_CUSHION_COMPONENT (self), NULL);
	return self->fluff;
}

void
lrg_cushion_component_shake (LrgCushionComponent *self,
                             gdouble              how_well)
{
	g_return_if_fail (LRG_IS_CUSHION_COMPONENT (self));
	if (self->holder.body != NULL)
		lrg_soft_body_shake (self->holder.body, how_well);
}

gboolean
lrg_cushion_component_rip (LrgCushionComponent *self,
                           const gfloat        *place,
                           gdouble              length)
{
	g_return_val_if_fail (LRG_IS_CUSHION_COMPONENT (self) && place != NULL, FALSE);
	return self->holder.body != NULL && lrg_soft_body_rip (self->holder.body, place, length, TRUE);
}

gdouble
lrg_cushion_component_restuff (LrgCushionComponent *self,
                               const gfloat        *place,
                               gdouble              reach)
{
	gdouble mass;
	guint   i;

	g_return_val_if_fail (LRG_IS_CUSHION_COMPONENT (self) && place != NULL, 0.0);
	if (self->fluff == NULL || self->holder.body == NULL)
		return 0.0;
	mass = lrg_soft_fluff_gather (self->fluff, place, reach);
	for (i = 0; i < lrg_soft_body_get_n_fillings (self->holder.body) && mass > 0.0; i++)
	{
		LrgSoftFilling            *filling = lrg_soft_body_get_filling (self->holder.body, i);
		g_autoptr(LrgSoftFilling)  back = NULL;

		if (lrg_soft_filling_get_kind (filling) != LRG_SOFT_FILLING_FIBRES)
			continue;
		/* gathered up by hand, it is as good as shaken */
		back = lrg_soft_filling_new (lrg_soft_filling_get_stuff (filling), mass);
		if (lrg_soft_body_put_filling (self->holder.body, i, back))
			return mass;
	}
	return 0.0;
}

void
lrg_cushion_component_sew (LrgCushionComponent *self)
{
	g_return_if_fail (LRG_IS_CUSHION_COMPONENT (self));
	if (self->holder.body != NULL)
		lrg_soft_body_sew (self->holder.body);
}

void
lrg_cushion_component_repair (LrgCushionComponent *self)
{
	g_return_if_fail (LRG_IS_CUSHION_COMPONENT (self));
	_lrg_soft_holder_renew (&self->holder);
	hide_flock (self);
	hide_slits (self);
	g_clear_object (&self->fluff);
}


static LrgSoftBody *
make_body (LrgComponent *component)
{
	LrgCushionComponent *self = LRG_CUSHION_COMPONENT (component);
	g_autoptr(LrgStuff)  cover = _lrg_soft_level_find_stuff (component, NULL, self->cover, "cotton", 1.0);
	const gfloat         half[3] = { 0.5f * self->size[0], 0.5f * self->size[1], 0.5f * self->size[2] };
	const gboolean       pillow = g_strcmp0 (self->shape, "box") != 0;
	/* fine enough for its height, coarse enough for its area */
	const gdouble        longest = MAX (self->size[0], self->size[2]);
	const gdouble        cell = self->cell > 0.0f ? self->cell : CLAMP (0.5 * self->size[1], longest / (longest > 1.2 ? 20.0 : 9.0), longest / 4.0);
	LrgSoftBody         *body = pillow ? lrg_soft_body_new_pillow (cover, half, cell) : lrg_soft_body_new_box (cover, half, cell);

	if (body == NULL)
		return NULL;
	fill (self, body);
	if (self->cover != NULL && *self->cover != '\0' && !lrg_soft_body_set_cover (body, cover, self->cover_thickness, self->seam > 0.0f ? self->seam : find_seam (cover, self->cover_thickness)))
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "a cushion cannot have a cover of %g m", self->cover_thickness);
	self->ripped = 0;
	return body;
}

/* ==== what others are told ==== */

static gdouble
get_mark (LrgComponent *component)
{
	return _lrg_soft_holder_mark (&LRG_CUSHION_COMPONENT (component)->holder);
}

static gboolean
write_state (LrgComponent   *component,
             LrgStateBuffer *buffer)
{
	return _lrg_soft_holder_write (&LRG_CUSHION_COMPONENT (component)->holder, buffer);
}

static gboolean
read_state (LrgComponent   *component,
            LrgStateBuffer *buffer)
{
	return _lrg_soft_holder_read (&LRG_CUSHION_COMPONENT (component)->holder, buffer);
}

const SoftTold *
_lrg_cushion_component_told (void)
{
	static const SoftTold told = { get_mark, write_state, read_state };

	return &told;
}

/* ==== the level ==== */

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *old_physics,
                        LrgDynamicsWorld *new_physics)
{
	(void) old_physics;
	_lrg_soft_holder_physics (&LRG_CUSHION_COMPONENT (client)->holder, new_physics);
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgCushionComponent *self = LRG_CUSHION_COMPONENT (client);

	(void) dt;
	if (!_lrg_soft_holder_begin (&self->holder, physics, self->cover, "cotton"))
		return;
}

static void
client_post_step (GObject          *client,
                  LrgDynamicsWorld *physics,
                  gfloat            dt)
{
	LrgCushionComponent *self = LRG_CUSHION_COMPONENT (client);

	_lrg_soft_holder_end (&self->holder, dt, self->sounds);
	if (self->holder.body == NULL)
		return;
	shed (self, physics, dt);
}

static const LrgPhysicsClientClass client_class = {
	client_physics_changed,
	client_pre_step,
	client_post_step,
	NULL
};

static void
lrg_cushion_component_late_update (LrgComponent *component,
                                   gfloat        delta)
{
	LrgCushionComponent *self = LRG_CUSHION_COMPONENT (component);

	(void) delta;
	_lrg_soft_holder_draw (&self->holder);
	draw_flock (self);
	draw_slits (self);
}

static void
lrg_cushion_component_world_entered (LrgComponent *component,
                                     LrgWorld3D   *world)
{
	_lrg_soft_holder_enter (&LRG_CUSHION_COMPONENT (component)->holder, world, &client_class);
}

static void
lrg_cushion_component_world_exited (LrgComponent *component,
                                    LrgWorld3D   *world)
{
	LrgCushionComponent *self = LRG_CUSHION_COMPONENT (component);

	hide_flock (self);
	hide_slits (self);
	_lrg_soft_holder_leave (&self->holder, world);
}


/* ==== saving ==== */

static const gchar *
lrg_cushion_component_get_save_id (LrgSaveable *saveable)
{
	return _lrg_soft_holder_save_id (&((LrgCushionComponent *) saveable)->holder);
}

static gboolean
lrg_cushion_component_save (LrgSaveable     *saveable,
                            LrgSaveContext  *context,
                            GError         **error)
{
	(void) error;
	_lrg_soft_holder_save (&((LrgCushionComponent *) saveable)->holder, context);
	return TRUE;
}

static gboolean
lrg_cushion_component_load (LrgSaveable     *saveable,
                            LrgSaveContext  *context,
                            GError         **error)
{
	(void) error;
	_lrg_soft_holder_load (&((LrgCushionComponent *) saveable)->holder, context);
	return TRUE;
}

static void
lrg_cushion_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_cushion_component_get_save_id;
	iface->save = lrg_cushion_component_save;
	iface->load = lrg_cushion_component_load;
}

/* ==== the object ==== */

LrgCushionComponent *
lrg_cushion_component_new (void)
{
	return g_object_new (LRG_TYPE_CUSHION_COMPONENT, NULL);
}

LrgSoftBody *
lrg_cushion_component_get_body (LrgCushionComponent *self)
{
	g_return_val_if_fail (LRG_IS_CUSHION_COMPONENT (self), NULL);
	return self->holder.body;
}

static void
lrg_cushion_component_get_property (GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgCushionComponent *self = LRG_CUSHION_COMPONENT (object);
	LrgSoftBody *body = self->holder.body;

	switch (prop_id)
	{
	case PROP_SHAPE: g_value_set_string (value, self->shape); break;
	case PROP_SIZE_X: g_value_set_float (value, self->size[0]); break;
	case PROP_SIZE_Y: g_value_set_float (value, self->size[1]); break;
	case PROP_SIZE_Z: g_value_set_float (value, self->size[2]); break;
	case PROP_CELL: g_value_set_float (value, self->cell); break;
	case PROP_COVER: g_value_set_string (value, self->cover); break;
	case PROP_COVER_THICKNESS: g_value_set_float (value, self->cover_thickness); break;
	case PROP_SEAM: g_value_set_float (value, self->seam); break;
	case PROP_FILLING: g_value_set_string (value, self->filling); break;
	case PROP_MASS: g_value_set_float (value, self->mass); break;
	case PROP_LAYERS: g_value_set_string (value, self->layers); break;
	case PROP_SPRING_MATERIAL: g_value_set_string (value, self->spring_material); break;
	case PROP_WIRE: g_value_set_float (value, self->wire); break;
	case PROP_COIL_WIDTH: g_value_set_float (value, self->coil_width); break;
	case PROP_TURNS: g_value_set_float (value, self->turns); break;
	case PROP_SPRINGS_BY_AREA: g_value_set_float (value, self->density); break;
	case PROP_HELD: g_value_set_string (value, self->holder.held); break;
	case PROP_SOUNDS: g_value_set_boolean (value, self->sounds); break;
	case PROP_LOAD: g_value_set_float (value, body != NULL ? (gfloat) (lrg_soft_body_get_load (body, NULL)) : 0.0f); break;
	case PROP_FLAT: g_value_set_float (value, body != NULL ? (gfloat) (find_flat (self, FALSE)) : 0.0f); break;
	case PROP_WORN: g_value_set_float (value, body != NULL ? (gfloat) (find_flat (self, TRUE)) : 0.0f); break;
	case PROP_HOLE: g_value_set_float (value, body != NULL ? (gfloat) (lrg_soft_body_get_hole (body, NULL)) : 0.0f); break;
	case PROP_WEIGHT: g_value_set_float (value, body != NULL ? (gfloat) (lrg_soft_thing_get_mass (LRG_SOFT_THING (body))) : 0.0f); break;
	case PROP_WARMTH: g_value_set_float (value, body != NULL ? (gfloat) (lrg_soft_body_get_warmth (body)) : 0.0f); break;
	case PROP_SPILLED: g_value_set_float (value, body != NULL ? (gfloat) (self->fluff != NULL ? lrg_soft_fluff_get_mass (self->fluff, NULL) : 0.0) : 0.0f); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_cushion_component_set_property (GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgCushionComponent *self = LRG_CUSHION_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_SHAPE: g_free (self->shape); self->shape = g_value_dup_string (value); break;
	case PROP_SIZE_X: self->size[0] = g_value_get_float (value); break;
	case PROP_SIZE_Y: self->size[1] = g_value_get_float (value); break;
	case PROP_SIZE_Z: self->size[2] = g_value_get_float (value); break;
	case PROP_CELL: self->cell = g_value_get_float (value); break;
	case PROP_COVER: g_free (self->cover); self->cover = g_value_dup_string (value); break;
	case PROP_COVER_THICKNESS: self->cover_thickness = g_value_get_float (value); break;
	case PROP_SEAM: self->seam = g_value_get_float (value); break;
	case PROP_FILLING: g_free (self->filling); self->filling = g_value_dup_string (value); break;
	case PROP_MASS: self->mass = g_value_get_float (value); break;
	case PROP_LAYERS: g_free (self->layers); self->layers = g_value_dup_string (value); break;
	case PROP_SPRING_MATERIAL: g_free (self->spring_material); self->spring_material = g_value_dup_string (value); break;
	case PROP_WIRE: self->wire = g_value_get_float (value); break;
	case PROP_COIL_WIDTH: self->coil_width = g_value_get_float (value); break;
	case PROP_TURNS: self->turns = g_value_get_float (value); break;
	case PROP_SPRINGS_BY_AREA: self->density = g_value_get_float (value); break;
	case PROP_HELD: g_free (self->holder.held); self->holder.held = g_value_dup_string (value); break;
	case PROP_SOUNDS: self->sounds = g_value_get_boolean (value); return;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	/* another one: made in the next step */
	lrg_cushion_component_repair (self);
}

static void
lrg_cushion_component_finalize (GObject *object)
{
	LrgCushionComponent *self = LRG_CUSHION_COMPONENT (object);

	_lrg_soft_holder_clear (&self->holder);
	g_free (self->shape);
	g_free (self->cover);
	g_free (self->filling);
	g_free (self->layers);
	g_free (self->spring_material);
	g_clear_object (&self->fluff);
	g_clear_pointer (&self->slit_corners, g_array_unref);
	g_clear_pointer (&self->slit_shares, g_array_unref);
	G_OBJECT_CLASS (lrg_cushion_component_parent_class)->finalize (object);
}

static void
lrg_cushion_component_class_init (LrgCushionComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	const GParamFlags seen = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_cushion_component_finalize;
	object_class->get_property = lrg_cushion_component_get_property;
	object_class->set_property = lrg_cushion_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_cushion_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_cushion_component_world_exited;
	LRG_COMPONENT_CLASS (klass)->late_update = lrg_cushion_component_late_update;

	/**
	 * LrgCushionComponent:shape:
	 *
	 * `pillow`: two sheets sewn together and blown up; or `box`.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SHAPE] = g_param_spec_string ("shape", NULL, "pillow or box", "pillow", flags);

	/**
	 * LrgCushionComponent:size-x:
	 *
	 * Metres along x.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SIZE_X] = g_param_spec_float ("size-x", NULL, "Metres along x", 0.01f, 100.0f, 0.6f, flags);

	/**
	 * LrgCushionComponent:size-y:
	 *
	 * Metres from bottom to top.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SIZE_Y] = g_param_spec_float ("size-y", NULL, "Metres high", 0.005f, 100.0f, 0.18f, flags);

	/**
	 * LrgCushionComponent:size-z:
	 *
	 * Metres along z.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SIZE_Z] = g_param_spec_float ("size-z", NULL, "Metres along z", 0.01f, 100.0f, 0.4f, flags);

	/**
	 * LrgCushionComponent:cell:
	 *
	 * Metres: the edge of the cubes it is worked out with; 0: by its size.  Half as large costs some
	 * sixteen times as much.
	 *
	 * Since: 0.45
	 */
	properties[PROP_CELL] = g_param_spec_float ("cell", NULL, "Edge of a cube, m; 0: by its size", 0.0f, 10.0f, 0.0f, flags);

	/**
	 * LrgCushionComponent:cover:
	 *
	 * The cloth of its cover, by name; empty: none.
	 *
	 * Since: 0.45
	 */
	properties[PROP_COVER] = g_param_spec_string ("cover", NULL, "Cloth of its cover", "cotton", flags);

	/**
	 * LrgCushionComponent:cover-thickness:
	 *
	 * Metres.
	 *
	 * Since: 0.45
	 */
	properties[PROP_COVER_THICKNESS] = g_param_spec_float ("cover-thickness", NULL, "Thickness of its cover, m", 0.00001f, 0.05f, 0.0003f, flags);

	/**
	 * LrgCushionComponent:seam:
	 *
	 * Newton that a metre of its seam bears; 0: a lockstitch of polyester, by the law of seams
	 * (#LrgFastening).
	 *
	 * Since: 0.45
	 */
	properties[PROP_SEAM] = g_param_spec_float ("seam", NULL, "N/m that its seam bears; 0: a lockstitch", 0.0f, 1000000000.0f, 0.0f, flags);

	/**
	 * LrgCushionComponent:filling:
	 *
	 * What is in it, by name: `down`, `feathers`, `cotton-filling`, `polyester-filling`,
	 * `wool-filling`, `fur`, `seat-foam`, `memory-foam` or any other.
	 *
	 * Since: 0.45
	 */
	properties[PROP_FILLING] = g_param_spec_string ("filling", NULL, "What is in it", "down", flags);

	/**
	 * LrgCushionComponent:mass:
	 *
	 * Kilograms of that; 0: as much as fills it.
	 *
	 * Since: 0.45
	 */
	properties[PROP_MASS] = g_param_spec_float ("mass", NULL, "kg in it; 0: until it is full", 0.0f, 10000.0f, 0.0f, flags);

	/**
	 * LrgCushionComponent:layers:
	 *
	 * In the place of `filling`: what lies one upon the other, from below, each with its height in
	 * metres: `springs 0.15, seat-foam 0.04, wool-filling 0.01`.  One without a height takes what
	 * is left.
	 *
	 * Since: 0.45
	 */
	properties[PROP_LAYERS] = g_param_spec_string ("layers", NULL, "Layers from below, with their heights", NULL, flags);

	/**
	 * LrgCushionComponent:spring-material:
	 *
	 * The wire of the layer `springs`.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SPRING_MATERIAL] = g_param_spec_string ("spring-material", NULL, "What springs are made of", "hard-steel", flags);

	/**
	 * LrgCushionComponent:wire:
	 *
	 * Metres: how thick that is.
	 *
	 * Since: 0.45
	 */
	properties[PROP_WIRE] = g_param_spec_float ("wire", NULL, "Wire of the springs, m", 0.0001f, 0.1f, 0.0019f, flags);

	/**
	 * LrgCushionComponent:coil-width:
	 *
	 * Metres across a coil, from the middle of the wire to the middle opposite.
	 *
	 * Since: 0.45
	 */
	properties[PROP_COIL_WIDTH] = g_param_spec_float ("coil-width", NULL, "Width of the springs, m", 0.001f, 1.0f, 0.055f, flags);

	/**
	 * LrgCushionComponent:turns:
	 *
	 * How many turns of a spring work.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TURNS] = g_param_spec_float ("turns", NULL, "Turns that work", 0.5f, 100.0f, 5.0f, flags);

	/**
	 * LrgCushionComponent:springs-by-area:
	 *
	 * How many springs stand on a square metre.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SPRINGS_BY_AREA] = g_param_spec_float ("springs-by-area", NULL, "Springs on a square metre", 0.1f, 10000.0f, 250.0f, flags);

	/**
	 * LrgCushionComponent:held:
	 *
	 * Which side its entity holds: `none`, `bottom` or `all`, for a cushion on a chair.  What is held
	 * goes with its entity, and does not move it.
	 *
	 * Since: 0.45
	 */
	properties[PROP_HELD] = g_param_spec_string ("held", NULL, "What holds it", "none", flags);

	/**
	 * LrgCushionComponent:sounds:
	 *
	 * Whether it is heard.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SOUNDS] = g_param_spec_boolean ("sounds", NULL, "Is heard", TRUE, flags);

	/**
	 * LrgCushionComponent:load:
	 *
	 * Newton that press it, the floor included.
	 *
	 * Since: 0.45
	 */
	properties[PROP_LOAD] = g_param_spec_float ("load", NULL, "N that press it", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, seen);

	/**
	 * LrgCushionComponent:flat:
	 *
	 * Share of the loft of its loose filling that is gone until it is shaken.
	 *
	 * Since: 0.45
	 */
	properties[PROP_FLAT] = g_param_spec_float ("flat", NULL, "Share of its loft that is gone", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, seen);

	/**
	 * LrgCushionComponent:worn:
	 *
	 * The largest share of its height that any of its layers lost for good.
	 *
	 * Since: 0.45
	 */
	properties[PROP_WORN] = g_param_spec_float ("worn", NULL, "Share that is gone for good", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, seen);

	/**
	 * LrgCushionComponent:hole:
	 *
	 * Metres of slits in its cover.
	 *
	 * Since: 0.45
	 */
	properties[PROP_HOLE] = g_param_spec_float ("hole", NULL, "m of slits", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, seen);

	/**
	 * LrgCushionComponent:weight:
	 *
	 * Kilograms, with the water in it.
	 *
	 * Since: 0.45
	 */
	properties[PROP_WEIGHT] = g_param_spec_float ("weight", NULL, "kg of all of it", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, seen);

	/**
	 * LrgCushionComponent:warmth:
	 *
	 * K m2/W that it holds back from top to bottom.
	 *
	 * Since: 0.45
	 */
	properties[PROP_WARMTH] = g_param_spec_float ("warmth", NULL, "K m2/W", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, seen);

	/**
	 * LrgCushionComponent:spilled:
	 *
	 * Kilograms that came out of it and lie or fly about.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SPILLED] = g_param_spec_float ("spilled", NULL, "kg that lie about", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, seen);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgCushionComponent::ripped:
	 * @self: the component
	 * @length: m of slits it has now
	 *
	 * Its cover ripped somewhere.
	 *
	 * Since: 0.45
	 */
	signals[SIGNAL_RIPPED] = g_signal_new ("ripped", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_DOUBLE);
}

static void
lrg_cushion_component_init (LrgCushionComponent *self)
{
	self->holder.component = LRG_COMPONENT (self);
	self->holder.tag = "cushion";
	self->holder.held = g_strdup ("none");
	self->holder.make = make_body;
	self->sounds = TRUE;
	self->shape = g_strdup ("pillow");
	self->cover = g_strdup ("cotton");
	self->filling = g_strdup ("down");
	self->spring_material = g_strdup ("hard-steel");
	self->size[0] = 0.6f;
	self->size[1] = 0.18f;
	self->size[2] = 0.4f;
	self->cover_thickness = 0.0003f;
	self->wire = 0.0019f;
	self->coil_width = 0.055f;
	self->turns = 5.0f;
	self->density = 250.0f;
	self->holder.write = write_more;
	self->holder.read = read_more;
}
