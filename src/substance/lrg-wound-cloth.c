/* lrg-wound-cloth.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "../graphics/lrg-gpu-thread-private.h"
#include "../graphics/lrg-hash-noise-private.h"
#include "../person/lrg-person-private.h"
#include "lrg-blood.h"
#include "lrg-condition-private.h"
#include "lrg-layers.h"
#include "lrg-substance-library.h"
#include "lrg-wound-cloth-private.h"
#include "lrg-wound-private.h"
#include "lrg-wound-settings-private.h"

#define SPOTS       (22000)     /* of a part: some 5 to 7 mm each */
#define COLOR_BIT   (0x4000)     /* GL_COLOR_BUFFER_BIT */
#define LINEAR      (0x2601)     /* GL_LINEAR */
#define TILE        (32)        /* pixels: what is painted at a time */
#define STAYS       (0.80f)     /* of what cloth holds clings to the threads and spreads no further: its edge is sharp */
#define SEEN        (1e-3f)     /* kg/m2: less is not seen */
#define MOST_HOLES  (32)
#define MOST_PATCHES (8u)
#define DRY_WATER   (1e-4f)

/* Where each pixel of a part's picture is on the body: for all who look so. */
typedef struct
{
	guint    side;
	guint16 *place;             /* 3 a pixel, by the box; 0xffff: nowhere */
	gfloat   low[3];
	gfloat   size[3];
	gfloat  *box;               /* 6 a tile: least and most; least > most: nothing */
	gboolean twice;             /* pixels that are at two places of the body */
} Map;

/* The spots of a shape by where they are. */
typedef struct
{
	LrgConditionSurface *surface;
	const LrgConditionLevel *level;
	gfloat   spacing;
	gfloat   low[3];
	gint     n[3];
	gint32  *first;
	gint32  *next;
	guint8  *inside;            /* nullable: a spot faces the body */
	Map     *map;               /* nullable */
} Shape;

typedef struct
{
	gfloat   at[3];
	gfloat   radius;
	gfloat   on[2][3];          /* a graze: a furrow from there over here to there; else the same place */
	gfloat   length;            /* of the furrow */
	gfloat   dent;              /* m it is pressed in round it; 0: nothing held there */
	gfloat   wide;              /* m, radius of that */
	gboolean out;
	gboolean graze;
	guint32  seed;
} Hole;

#define LONG_HOLE (2)      /* a `graze` that is a hole */

/* Blood that comes over more than a spot. */
typedef struct
{
	gint    spot;
	gdouble mass;
	gdouble radius;
} Patch;

/* What came since it was worked out last. */
typedef struct
{
	gfloat   *waits;                    /* kg a spot; nullable */
	Patch     patches[MOST_PATCHES];    /* the same, wider than a spot */
	guint     n_patches;
	gboolean  any;
} Incoming;

/* A tile of the picture, painted and not on the card yet. */
typedef struct
{
	guint  t;
	guint8 color[4 * TILE * TILE];
	guint8 orm[TILE * TILE];
	guint8 normal[4 * TILE * TILE];
} Painted;

/*
 * Who may touch what: a cloth is worked out and painted by whoever has it, on any thread,
 * one at a time (_lrg_wound_cloth_advance(), _pass(), _rain(), _prepare()).  Blood and
 * holes may come in meanwhile from the thread of the level: they wait in `in` and
 * `new_holes` until _lrg_wound_cloth_hand_over(), for which nobody may be working on it.
 * The shape is made once and read by all.
 */
struct _WoundCloth
{
	LrgPerson          *person;     /* nullable */
	guint               part;
	Shape              *shape;
	LrgWoundSettings   *settings;
	LrgConditionKinds  *kinds;
	LrgCondition       *condition;
	LrgConditionTraits  traits;
	guint               runs;       /* channels */
	guint               water;
	guint               solid;
	guint               age;
	gfloat              hold;       /* kg/m2 of blood that stay in the threads */
	gdouble             damp;       /* kg/m2 of rain or a bath that are in it, all over */
	gfloat              gravity[3];
	gboolean            skin;
	gboolean            tight;      /* nothing goes in */
	gdouble             time;
	gdouble             owed;       /* s not worked out yet */
	Incoming            in[2];
	guint               open;       /* the one that blood comes into */
	gfloat             *there;      /* kg/m2 a spot as it was worked out last; nullable */
	gfloat             *there_next;
	gboolean            apart;      /* somebody hands over by themselves */
	gdouble             dried;
	gfloat             *rows;       /* 4 a bone: how high a place of it is; nullable */
	guint               n_rows;

	Hole                holes[MOST_HOLES];
	guint               n_holes;
	GArray             *new_holes;  /* Hole */

	const Shape        *over;       /* what was asked about last; only compared */
	gint32             *over_spot;  /* a spot: the one over it, -1 none, -2 not looked for */

	/* what the picture shows */
	guint               side;
	gfloat             *shown;      /* 3 a spot: mass, wet, fade */
	guint8             *dirty;      /* a tile */
	gboolean            all_dirty;
	gboolean            bloodless;  /* blood is switched off: only holes are shown */
	guint               turn;       /* the tile that is looked at next */
	gboolean            renew;      /* another picture is needed: the clean one, and @painted holds all that is stained */
	GArray             *painted;    /* Painted */
	gboolean            has_orm;
	gboolean            has_normal;
	/* the same, handed out to whoever draws: the thread for cloth does not touch it */
	struct
	{
		gboolean renew;
		GArray  *painted;
		guint    side;
		gboolean has_orm;
		gboolean has_normal;
	}                   out;
	gconstpointer       window;     /* whose the textures are */
	GrlTexture         *color;
	GrlTexture         *orm;
	GrlTexture         *normal;     /* nullable: with what is pressed in */
	gfloat             *mean;       /* 3 a tile of the picture: light of its threads, or < 0 */
	LrgMaterial        *material;
};

/* ==========================================================================
 * Shapes
 * ========================================================================== */

static void
map_free (Map *map)
{
	if (map == NULL)
		return;
	g_free (map->place);
	g_free (map->box);
	g_free (map);
}

static void
shape_free (gpointer data)
{
	Shape *shape = data;

	if (shape == NULL)
		return;
	g_clear_object (&shape->surface);
	g_free (shape->first);
	g_free (shape->next);
	g_free (shape->inside);
	map_free (shape->map);
	g_free (shape);
}

static gint
bucket_of (const Shape *shape,
           gint         k,
           gfloat       v)
{
	return CLAMP ((gint) floorf ((v - shape->low[k]) / (2.0f * shape->spacing)), 0, shape->n[k] - 1);
}

static Shape *
shape_new (LrgConditionSurface *surface)
{
	Shape        *shape = g_new0 (Shape, 1);
	const guint   n = lrg_condition_surface_get_n_cells (surface);
	const gfloat *p;
	gfloat        high[3];
	guint         i;
	guint         k;

	shape->surface = g_object_ref (surface);
	shape->level = _lrg_condition_surface_level (surface, n);
	shape->spacing = (gfloat) sqrt (lrg_condition_surface_get_area (surface) / n);
	p = shape->level->position;
	for (k = 0; k < 3; k++)
		shape->low[k] = high[k] = p[k];
	for (i = 0; i < n; i++)
		for (k = 0; k < 3; k++)
		{
			shape->low[k] = MIN (shape->low[k], p[3 * i + k]);
			high[k] = MAX (high[k], p[3 * i + k]);
		}
	for (k = 0; k < 3; k++)
		shape->n[k] = CLAMP ((gint) ((high[k] - shape->low[k]) / (2.0f * shape->spacing)) + 1, 1, 512);
	shape->first = g_new (gint32, (gsize) shape->n[0] * shape->n[1] * shape->n[2]);
	memset (shape->first, 0xff, sizeof (gint32) * shape->n[0] * shape->n[1] * shape->n[2]);
	shape->next = g_new (gint32, n);
	for (i = 0; i < n; i++)
	{
		const gsize b = ((gsize) bucket_of (shape, 0, p[3 * i]) * shape->n[1] + bucket_of (shape, 1, p[3 * i + 1])) * shape->n[2]
		                + bucket_of (shape, 2, p[3 * i + 2]);

		shape->next[i] = shape->first[b];
		shape->first[b] = (gint32) i;
	}
	return shape;
}

/* Draws the triangles into their picture, each pixel with its place. */
static Map *
map_new (const LrgMeshData *mesh,
         guint              side)
{
	const gfloat     *p = lrg_mesh_data_get_positions (mesh, NULL);
	const gfloat     *uv = lrg_mesh_data_get_uvs (mesh, NULL);
	const guint32    *index = lrg_mesh_data_get_indices (mesh, NULL);
	const guint       n_vertices = lrg_mesh_data_get_n_vertices (mesh);
	const guint       n_triangles = lrg_mesh_data_get_n_triangles (mesh);
	const guint       tiles = side / TILE;
	Map              *map;
	guint             twice = 0;
	guint             drawn = 0;
	guint             i;
	guint             k;
	guint             turn;
	gint              x;
	gint              y;

	if (p == NULL || uv == NULL || index == NULL || n_vertices == 0)
		return NULL;
	map = g_new0 (Map, 1);
	map->side = side;
	map->place = g_new (guint16, (gsize) 3 * side * side);
	memset (map->place, 0xff, sizeof (guint16) * 3 * side * side);
	for (k = 0; k < 3; k++)
	{
		gfloat high = p[k];

		map->low[k] = p[k];
		for (i = 1; i < n_vertices; i++)
		{
			map->low[k] = MIN (map->low[k], p[3 * i + k]);
			high = MAX (high, p[3 * i + k]);
		}
		map->size[k] = MAX (high - map->low[k], 1e-4f);
	}
	for (i = 0; i < n_triangles; i++)
	{
		const guint32 *t = index + 3 * i;
		gfloat         a[2], b[2], c[2];
		gfloat         area;
		gint           x0, x1, y0, y1;

		for (k = 0; k < 2; k++)
		{
			a[k] = uv[2 * t[0] + k] * (gfloat) side - 0.5f;
			b[k] = uv[2 * t[1] + k] * (gfloat) side - 0.5f;
			c[k] = uv[2 * t[2] + k] * (gfloat) side - 0.5f;
		}
		area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
		if (fabsf (area) < 1e-9f)
			continue;
		x0 = MAX ((gint) floorf (MIN (a[0], MIN (b[0], c[0]))), 0);
		x1 = MIN ((gint) ceilf (MAX (a[0], MAX (b[0], c[0]))), (gint) side - 1);
		y0 = MAX ((gint) floorf (MIN (a[1], MIN (b[1], c[1]))), 0);
		y1 = MIN ((gint) ceilf (MAX (a[1], MAX (b[1], c[1]))), (gint) side - 1);
		for (y = y0; y <= y1; y++)
			for (x = x0; x <= x1; x++)
			{
				const gfloat wb = ((gfloat) x - a[0]) * (c[1] - a[1]) - ((gfloat) y - a[1]) * (c[0] - a[0]);
				const gfloat wc = (b[0] - a[0]) * ((gfloat) y - a[1]) - (b[1] - a[1]) * ((gfloat) x - a[0]);
				const gfloat u = wb / area;
				const gfloat v = wc / area;
				guint16     *at = map->place + 3 * ((gsize) y * side + (guint) x);
				gfloat       far = 0.0f;
				gboolean     there;

				if (u < -1e-4f || v < -1e-4f || u + v > 1.0002f)
					continue;
				there = at[0] != 0xffff;
				for (k = 0; k < 3; k++)
				{
					const gfloat w = p[3 * t[0] + k] + u * (p[3 * t[1] + k] - p[3 * t[0] + k]) + v * (p[3 * t[2] + k] - p[3 * t[0] + k]);
					const guint16 q = (guint16) CLAMP ((w - map->low[k]) / map->size[k] * 65534.0f, 0.0f, 65534.0f);

					if (there)
						far += fabsf ((gfloat) q - (gfloat) at[k]) / 65534.0f * map->size[k];
					at[k] = q;
				}
				drawn++;
				twice += far > 0.02f;
			}
	}
	map->twice = twice > drawn / 50;
	/* two pixels round each piece, for what mipmaps mix in */
	for (turn = 0; turn < 2; turn++)
	{
		g_autofree guint16 *was = g_memdup2 (map->place, sizeof (guint16) * 3 * side * side);

		for (y = 0; y < (gint) side; y++)
			for (x = 0; x < (gint) side; x++)
			{
				static const gint beside[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
				guint16          *at = map->place + 3 * ((gsize) y * side + (guint) x);

				for (k = 0; k < 4 && at[0] == 0xffff; k++)
				{
					const gint xx = x + beside[k][0];
					const gint yy = y + beside[k][1];

					if (xx >= 0 && yy >= 0 && xx < (gint) side && yy < (gint) side && was[3 * ((gsize) yy * side + (guint) xx)] != 0xffff)
						memcpy (at, was + 3 * ((gsize) yy * side + (guint) xx), 3 * sizeof (guint16));
				}
			}
	}
	map->box = g_new (gfloat, 6 * tiles * tiles);
	for (i = 0; i < tiles * tiles; i++)
	{
		gfloat *box = map->box + 6 * i;

		for (k = 0; k < 3; k++)
		{
			box[k] = G_MAXFLOAT;
			box[3 + k] = -G_MAXFLOAT;
		}
		for (y = 0; y < TILE; y++)
			for (x = 0; x < TILE; x++)
			{
				const guint16 *at = map->place + 3 * ((gsize) ((i / tiles) * TILE + (guint) y) * side + (i % tiles) * TILE + (guint) x);

				if (at[0] != 0xffff)
					for (k = 0; k < 3; k++)
					{
						const gfloat w = map->low[k] + (gfloat) at[k] / 65534.0f * map->size[k];

						box[k] = MIN (box[k], w);
						box[3 + k] = MAX (box[3 + k], w);
					}
			}
	}
	return map;
}

/* The side of a shape that faces the body. */
static void
find_inside (Shape      *shape,
             LrgAnatomy *anatomy)
{
	const LrgConditionLevel *level = shape->level;
	guint8                  *inside;
	guint                    i;

	if (shape->inside != NULL)
		return;
	inside = g_new0 (guint8, level->n);
	for (i = 0; i < level->n; i++)
	{
		gfloat out[3];

		_lrg_anatomy_get_outward (anatomy, level->position + 3 * i, out);
		inside[i] = out[0] * level->normal[3 * i] + out[1] * level->normal[3 * i + 1] + out[2] * level->normal[3 * i + 2] < -0.25f;
	}
	shape->inside = inside;
}

/* Where the pixels of a part's picture are; one at a time. */
static void
make_map (Shape     *shape,
          LrgPerson *person,
          guint      part)
{
	GrlImage *base = _lrg_person_get_part_image (person, part, 0);
	guint     side;

	if (shape->map != NULL || base == NULL || ((const Image *) grl_image_get_handle (base))->format != PIXELFORMAT_UNCOMPRESSED_R8G8B8A8)
		return;
	side = (guint) ((const Image *) grl_image_get_handle (base))->width;
	shape->map = map_new (lrg_person_get_part_mesh (person, part, 0), MAX (side / TILE * TILE, TILE));
}

/* Shapes and maps are made on any thread, one at a time. */
static GMutex shapes;

static Shape *make_shape (LrgPerson *person,
                          guint      part);

static Shape *
shape_of (LrgPerson *person,
          guint      part)
{
	Shape *shape;

	g_mutex_lock (&shapes);
	shape = make_shape (person, part);
	g_mutex_unlock (&shapes);
	return shape;
}

void
_lrg_wound_cloth_prewarm (LrgPerson  *person,
                          guint       part,
                          LrgAnatomy *anatomy,
                          gboolean    picture)
{
	Shape *shape;

	g_mutex_lock (&shapes);
	shape = make_shape (person, part);
	if (shape != NULL && anatomy != NULL)
		find_inside (shape, anatomy);
	if (shape != NULL && picture)
		make_map (shape, person, part);
	g_mutex_unlock (&shapes);
}

/* The shape of a part, made once for all who are that person. */
static Shape *
make_shape (LrgPerson *person,
            guint      part)
{
	g_autofree gchar               *key = g_strdup_printf ("lrg-wound-shape-%u", part);
	Shape                          *shape = g_object_get_data (G_OBJECT (person), key);
	const LrgMeshData              *mesh;
	const gfloat                   *p;
	const guint32                  *index;
	g_autoptr(LrgConditionSurface)  surface = NULL;
	g_autoptr(GError)               error = NULL;

	if (shape != NULL)
		return shape;
	mesh = lrg_person_get_part_mesh (person, part, 0);
	if (mesh == NULL || lrg_mesh_data_is_empty (mesh))
		return NULL;
	p = lrg_mesh_data_get_positions (mesh, NULL);
	index = lrg_mesh_data_get_indices (mesh, NULL);
	/* by place: seams of the picture are none of the cloth */
	surface = lrg_condition_surface_new_mesh (p, 3 * (gsize) lrg_mesh_data_get_n_vertices (mesh), NULL, index,
	                                          3 * (gsize) lrg_mesh_data_get_n_triangles (mesh), SPOTS, &error);
	if (surface == NULL)
	{
		g_warning ("wound3d: %s: %s", lrg_person_get_part_name (person, part), error->message);
		return NULL;
	}
	{
		/* what each corner moves with most */
		const guint16     *joints = lrg_mesh_data_get_joints (mesh, NULL);
		const gfloat      *weights = lrg_mesh_data_get_weights (mesh, NULL);
		const guint        n = lrg_mesh_data_get_n_vertices (mesh);
		g_autofree guint8 *parts = g_new0 (guint8, n);
		guint              i;
		guint              k;

		for (i = 0; joints != NULL && weights != NULL && i < n; i++)
		{
			guint most = 0;

			for (k = 1; k < 4; k++)
				if (weights[4 * i + k] > weights[4 * i + most])
					most = k;
			parts[i] = (guint8) MIN (joints[4 * i + most], 255);
		}
		lrg_condition_surface_set_parts (surface, p, 3 * (gsize) n, parts);
	}
	shape = shape_new (surface);
	g_object_set_data_full (G_OBJECT (person), key, shape, shape_free);
	return shape;
}

/* ==========================================================================
 * Making one
 * ========================================================================== */

static gdouble
ask (LrgLayers   *layers,
     guint        layer,
     const gchar *property,
     gdouble      otherwise)
{
	const gdouble v = lrg_layers_ask (layers, layer, property, NAN, NAN, NAN);

	return isfinite (v) ? v : otherwise;
}

static void
read_layers (WoundCloth *self,
             LrgLayers  *layers)
{
	gdouble capacity = 0.0;
	gdouble by = 0.0;
	gdouble thickness = 0.0;
	gdouble uptakes = 0.0;
	guint   i;

	/* the first alone: "cotton" for what nobody knows */
	(void) lrg_condition_traits_init (&self->traits, NULL, (gpointer) "cotton", 3e-4);
	if (layers == NULL)
	{
		/* a layer that has run over skin and dries there */
		self->skin = TRUE;
		self->traits.capacity = 5.0;
		self->traits.spread = 0.0;
		self->traits.uptake = 10.0;
		self->hold = 0.35f;
		return;
	}
	/* wax sheds it; wool turns it away too, but has room for it when it is pressed in */
	self->tight = lrg_layers_get_n (layers) > 0 && ask (layers, 0, "water-angle", 60.0) > 100.0 && ask (layers, 0, "water-capacity", 0.0) < 0.5;
	for (i = 0; i < lrg_layers_get_n (layers); i++)
	{
		const gdouble thick = lrg_layers_get_thickness (layers, i);
		const gdouble holds = ask (layers, i, "water-capacity", 0.0) * ask (layers, i, "density", 500.0);
		const gdouble uptake = ask (layers, i, "water-uptake", 0.0);

		capacity += holds * thick;
		thickness += thick;
		uptakes = MAX (uptakes, uptake);
		/* S fills C: with a D that grows with the wetness S^2 = 0.45 D C^2 (Parlange 1975) */
		if (holds > 0.0)
			by = MAX (by, uptake * uptake / (holds * holds) / 0.45);
	}
	self->traits.thickness = MAX (thickness, 1e-5);
	self->traits.capacity = MAX (capacity * (1.0 - STAYS), 1e-3);
	self->hold = (gfloat) MAX (capacity * STAYS, 2e-3);
	self->traits.spread = CLAMP (by * LRG_BLOOD_BY_WATER * LRG_BLOOD_BY_WATER * _lrg_wound_settings_k (self->settings, WOUND_K_CLOTH_SPREAD), 0.0, 1e-4);
	self->traits.uptake = uptakes * LRG_BLOOD_BY_WATER;
	/* a little clings to threads that are full */
	self->traits.film = self->traits.puddle = 0.01;
}

/* A film of blood runs as much slower than water as it is thicker. */
static void
run_slowly (LrgCondition *condition)
{
	g_autoptr(LrgConditionSettings) slow = lrg_condition_settings_new ();

	g_object_set (slow, "running-speed", 1.0 / 5.8, "fastest-run", 0.12, NULL);
	lrg_condition_set_settings (condition, slow);
}

static WoundCloth *
cloth_new (Shape            *shape,
           LrgLayers        *layers,
           LrgWoundSettings *settings)
{
	static const struct { const gchar *name; gboolean level; LrgConditionLaw law; } channels[4] = {
		{ "blood", FALSE, LRG_CONDITION_LAW_SOAK }, { "blood-water", FALSE, LRG_CONDITION_LAW_NONE },
		{ "blood-solid", FALSE, LRG_CONDITION_LAW_NONE }, { "blood-age", TRUE, LRG_CONDITION_LAW_NONE }
	};
	WoundCloth *self = g_new0 (WoundCloth, 1);
	guint       at[4];
	guint       i;

	self->shape = shape;
	self->settings = settings != NULL ? g_object_ref (settings) : NULL;
	self->gravity[1] = -9.81f;
	self->new_holes = g_array_new (FALSE, FALSE, sizeof (Hole));
	self->painted = g_array_new (FALSE, FALSE, sizeof (Painted));
	self->out.painted = g_array_new (FALSE, FALSE, sizeof (Painted));
	self->kinds = lrg_condition_kinds_new ();
	for (i = 0; i < 4; i++)
	{
		LrgConditionChannel channel = { NULL, "kg/m2", 0.0, 1000.0, 0.0, 1e-5, FALSE, FALSE, LRG_CONDITION_LAW_NONE, 0.0 };

		channel.name = channels[i].name;
		channel.law = channels[i].law;
		if (channels[i].level)
		{
			channel.unit = "s";
			channel.is_level = TRUE;
			channel.maximum = 1e9;
			channel.precision = 0.1;
		}
		at[i] = (guint) lrg_condition_kinds_add_channel (self->kinds, &channel, NULL, NULL, NULL, NULL);
	}
	self->runs = at[0];
	self->water = at[1];
	self->solid = at[2];
	self->age = at[3];
	self->condition = lrg_condition_new_on (self->kinds, shape->surface, 0.0);
	run_slowly (self->condition);
	read_layers (self, layers);
	self->all_dirty = TRUE;
	return self;
}

WoundCloth *
_lrg_wound_cloth_new (LrgPerson        *person,
                      guint             part,
                      LrgLayers        *layers,
                      LrgWoundSettings *settings)
{
	Shape      *shape = shape_of (person, part);
	WoundCloth *self;

	if (shape == NULL)
		return NULL;
	self = cloth_new (shape, layers, settings);
	self->person = g_object_ref (person);
	self->part = part;
	return self;
}

WoundCloth *
_lrg_wound_cloth_new_on (LrgConditionSurface *surface,
                         LrgLayers           *layers,
                         LrgWoundSettings    *settings)
{
	return cloth_new (shape_new (surface), layers, settings);
}

static void
drop_picture (WoundCloth *self)
{
	guint i;

	self->renew = self->out.renew = FALSE;
	g_array_set_size (self->painted, 0);
	g_array_set_size (self->out.painted, 0);
	self->has_orm = self->has_normal = FALSE;
	if (self->window != NULL && self->window != _lrg_gpu_window_context ())
	{
		/* they went with their window; their names may be somebody else's by now */
		GrlTexture *gone[3] = { self->color, self->orm, self->normal };

		for (i = 0; i < 3; i++)
			if (gone[i] != NULL)
				((Texture2D *) grl_texture_get_handle (gone[i]))->id = 0;
	}
	self->window = NULL;
	g_clear_object (&self->color);
	g_clear_object (&self->orm);
	g_clear_object (&self->normal);
	g_clear_object (&self->material);
	g_clear_pointer (&self->dirty, g_free);
	g_clear_pointer (&self->mean, g_free);
	self->side = 0;
}

void
_lrg_wound_cloth_free (WoundCloth *self)
{
	if (self == NULL)
		return;
	drop_picture (self);
	g_free (self->shown);
	g_free (self->rows);
	g_free (self->in[0].waits);
	g_free (self->in[1].waits);
	g_free (self->there);
	g_free (self->there_next);
	g_array_unref (self->new_holes);
	g_array_unref (self->painted);
	g_array_unref (self->out.painted);
	g_free (self->over_spot);
	lrg_condition_free (self->condition);
	g_object_unref (self->kinds);
	g_clear_object (&self->settings);
	if (self->person == NULL)
		shape_free (self->shape);
	g_clear_object (&self->person);
	g_free (self);
}

void
_lrg_wound_cloth_set_settings (WoundCloth       *self,
                               LrgWoundSettings *settings)
{
	if (g_set_object (&self->settings, settings))
		self->all_dirty = TRUE;
}

void
_lrg_wound_cloth_set_bloody (WoundCloth *self,
                             gboolean    bloody)
{
	if (self->bloodless == !bloody)
		return;
	self->bloodless = !bloody;
	self->all_dirty = TRUE;
}

void
_lrg_wound_cloth_find_inside (WoundCloth *self,
                              LrgAnatomy *anatomy)
{
	g_mutex_lock (&shapes);
	find_inside (self->shape, anatomy);
	g_mutex_unlock (&shapes);
}

gdouble
_lrg_wound_cloth_get_hold (WoundCloth *self)
{
	return self->hold + self->traits.capacity;
}

gboolean
_lrg_wound_cloth_drinks (WoundCloth *self)
{
	return !self->tight;
}

/* ==========================================================================
 * Blood
 * ========================================================================== */

/* The spot next to a place, -1 when none is within @within. */
static gint
near_by (const Shape  *shape,
         const gfloat *p,
         gfloat        within)
{
	gint   b[3];
	gint   best = -1;
	gfloat least = within * within;
	gint   reach;
	gint   x, y, z;
	guint  k;

	for (k = 0; k < 3; k++)
		b[k] = bucket_of (shape, (gint) k, p[k]);
	/* the box of the spots is no place of its own */
	for (k = 0; k < 3; k++)
		if (p[k] < shape->low[k] - within || p[k] > shape->low[k] + 2.0f * shape->spacing * (gfloat) shape->n[k] + within)
			return -1;
	for (reach = 1; reach <= 4 && best < 0; reach++)
		for (x = MAX (b[0] - reach, 0); x <= MIN (b[0] + reach, shape->n[0] - 1); x++)
			for (y = MAX (b[1] - reach, 0); y <= MIN (b[1] + reach, shape->n[1] - 1); y++)
				for (z = MAX (b[2] - reach, 0); z <= MIN (b[2] + reach, shape->n[2] - 1); z++)
				{
					gint32 i;

					for (i = shape->first[((gsize) x * shape->n[1] + y) * shape->n[2] + z]; i >= 0; i = shape->next[i])
					{
						const gfloat *q = shape->level->position + 3 * i;
						const gfloat  d = (q[0] - p[0]) * (q[0] - p[0]) + (q[1] - p[1]) * (q[1] - p[1]) + (q[2] - p[2]) * (q[2] - p[2]);

						if (d < least && (shape->inside == NULL || shape->inside[i] == 0))
						{
							least = d;
							best = i;
						}
					}
				}
	return best;
}

static gint
nearest (const Shape  *shape,
         const gfloat *p)
{
	const gint near_one = near_by (shape, p, 0.05f);

	return near_one >= 0 ? near_one : (gint) lrg_condition_surface_find_cell (shape->surface, p);
}

gboolean
_lrg_wound_cloth_is_near (WoundCloth   *self,
                          const gfloat *rest,
                          gfloat        within)
{
	return near_by (self->shape, rest, within) >= 0;
}

gdouble
_lrg_wound_cloth_add (WoundCloth   *self,
                      const gfloat *rest,
                      gdouble       radius,
                      gdouble       mass)
{
	Incoming *in = &self->in[self->open];
	Patch    *patch = NULL;
	gint      spot;
	guint     k;

	if (!(mass > 0.0) || !isfinite (mass))
		return 0.0;
	spot = nearest (self->shape, rest);
	in->any = TRUE;
	if (radius < self->shape->spacing)
	{
		/* small and many: they go in together */
		if (in->waits == NULL)
			in->waits = g_new0 (gfloat, self->shape->level->n);
		in->waits[spot] += (gfloat) mass;
		return mass;
	}
	for (k = 0; k < in->n_patches && patch == NULL; k++)
		if (in->patches[k].spot == spot)
			patch = &in->patches[k];
	if (patch == NULL)
	{
		/* more places than that at a time are none that anybody tells apart */
		patch = &in->patches[in->n_patches < MOST_PATCHES ? in->n_patches++ : MOST_PATCHES - 1];
		patch->spot = spot;
	}
	patch->mass += mass;
	patch->radius = MAX (patch->radius, radius);
	return mass;
}

gdouble
_lrg_wound_cloth_get_at (WoundCloth   *self,
                         const gfloat *rest)
{
	const gint i = nearest (self->shape, rest);

	return (self->there != NULL ? self->there[i] : 0.0f)
	       + (self->in[self->open].waits != NULL ? self->in[self->open].waits[i] / self->shape->level->area[i] : 0.0f);
}

void
_lrg_wound_cloth_set_apart (WoundCloth *self)
{
	self->apart = TRUE;
}

void
_lrg_wound_cloth_hand_over (WoundCloth *self)
{
	guint i;

	self->open ^= 1u;
	if (self->there_next != NULL)
	{
		gfloat *there = self->there;

		self->there = self->there_next;
		self->there_next = there;
	}
	for (i = 0; i < self->new_holes->len; i++)
	{
		if (self->n_holes >= MOST_HOLES)
		{
			memmove (self->holes, self->holes + 1, sizeof (Hole) * (MOST_HOLES - 1));
			self->n_holes--;
		}
		self->holes[self->n_holes++] = g_array_index (self->new_holes, Hole, i);
		self->all_dirty = TRUE;
	}
	g_array_set_size (self->new_holes, 0);
}

/* What was handed over goes in. */
static void
take_in (WoundCloth *self)
{
	Incoming *in = &self->in[self->open ^ 1u];
	gfloat   *runs;
	guint     i;

	if (!in->any)
		return;
	for (i = 0; i < in->n_patches; i++)
		(void) lrg_condition_add (self->condition, self->runs, self->shape->level->position + 3 * in->patches[i].spot, in->patches[i].radius, in->patches[i].mass);
	memset (in->patches, 0, sizeof in->patches);
	in->n_patches = 0;
	runs = in->waits != NULL ? _lrg_condition_edit (self->condition, self->runs) : NULL;
	if (runs != NULL)
	{
		for (i = 0; i < self->shape->level->n; i++)
			runs[i] += in->waits[i] / self->shape->level->area[i];
		memset (in->waits, 0, sizeof (gfloat) * self->shape->level->n);
		_lrg_condition_edited (self->condition, self->runs);
	}
	in->any = FALSE;
}

/* What the thread of the level is told of it while others work on it. */
static void
tell_there (WoundCloth *self)
{
	const gfloat solids = (gfloat) MAX (_lrg_wound_settings_k (self->settings, WOUND_K_SOLIDS), 0.01);
	const gfloat *runs = _lrg_condition_edit (self->condition, self->runs);
	const gfloat *solid = _lrg_condition_edit (self->condition, self->solid);
	guint         i;

	if (self->there_next == NULL)
		self->there_next = g_new (gfloat, self->shape->level->n);
	for (i = 0; runs != NULL && solid != NULL && i < self->shape->level->n; i++)
		self->there_next[i] = runs[i] + solid[i] / solids;
}

static gfloat
height_of (const WoundCloth *self,
           guint             i)
{
	const LrgConditionLevel *level = self->shape->level;
	const gfloat            *p = level->position + 3 * i;
	const gfloat            *row;

	if (self->rows == NULL)
		return p[1];
	row = self->rows + 4 * MIN ((guint) level->part[i], self->n_rows - 1);
	return row[0] * p[0] + row[1] * p[1] + row[2] * p[2] + row[3];
}

/* The share of its room that water has. */
static gfloat
damp_share (const WoundCloth *self)
{
	const gdouble room = self->hold + self->traits.capacity;

	return room > 0.0 && !self->skin ? (gfloat) CLAMP (self->damp / room, 0.0, 1.0) : 0.0f;
}

void
_lrg_wound_cloth_wet (WoundCloth *self,
                      gdouble     water)
{
	const gdouble room = self->hold + self->traits.capacity;

	if (isfinite (water) && !self->skin && !self->tight)
		self->damp = CLAMP (self->damp + water, 0.0, room);
}

gdouble
_lrg_wound_cloth_get_damp (WoundCloth *self)
{
	return self->damp;
}

gdouble
_lrg_wound_cloth_rain (WoundCloth *self,
                       gdouble     water)
{
	const guint  n = self->shape->level->n;
	const gfloat gel = (gfloat) _lrg_wound_settings_k (self->settings, WOUND_K_GEL_TIME);
	gfloat      *runs;
	gfloat      *wet;
	gfloat      *solid;
	gfloat      *age;
	gdouble      washed = 0.0;
	guint        i;

	if (!(water > 0.0) || !isfinite (water))
		return 0.0;
	/* what it has room for stays; what is more runs down over it and takes blood along */
	if (!self->skin && !self->tight)
	{
		const gdouble room = MAX (self->hold + self->traits.capacity - self->damp, 0.0);
		const gdouble stays = MIN (water, room);

		self->damp += stays;
		water -= stays;
	}
	if (!(water > 0.0) || lrg_condition_get (self->condition, self->runs) + lrg_condition_get (self->condition, self->solid) <= 0.0)
		return 0.0;
	take_in (self);
	runs = _lrg_condition_edit (self->condition, self->runs);
	wet = _lrg_condition_edit (self->condition, self->water);
	solid = _lrg_condition_edit (self->condition, self->solid);
	age = _lrg_condition_edit (self->condition, self->age);
	if (runs == NULL || wet == NULL || solid == NULL || age == NULL)
		return 0.0;
	for (i = 0; i < n; i++)
	{
		const gfloat old = MIN (age[i] / gel, 4.0f);
		/* kg/m2 of water that take 1 - 1/e of it: fresh blood on skin 1, in cloth 4, and
		 * five times that when it has set (guesses) */
		const gfloat needs = (self->skin ? 1.0f : 4.0f) * (1.0f + old);
		const gfloat goes = -expm1f (-(gfloat) water / needs);

		if (runs[i] <= 0.0f && solid[i] <= 0.0f)
			continue;
		washed += goes * (runs[i] + wet[i] + solid[i]) * self->shape->level->area[i];
		runs[i] *= 1.0f - goes;
		wet[i] *= 1.0f - goes;
		solid[i] *= 1.0f - goes;
	}
	_lrg_condition_edited (self->condition, self->runs);
	_lrg_condition_edited (self->condition, self->water);
	_lrg_condition_edited (self->condition, self->solid);
	return washed;
}

void
_lrg_wound_cloth_set_gravity (WoundCloth   *self,
                              const gfloat *gravity)
{
	memcpy (self->gravity, gravity, sizeof self->gravity);
}

void
_lrg_wound_cloth_set_pose (WoundCloth   *self,
                           const gfloat *pose,
                           guint         n)
{
	guint i;
	guint k;

	if (pose == NULL || n == 0)
		return;
	if (self->n_rows != n)
	{
		g_free (self->rows);
		self->rows = g_new (gfloat, 4 * n);
		self->n_rows = n;
	}
	for (i = 0; i < n; i++)
		for (k = 0; k < 4; k++)
			self->rows[4 * i + k] = pose[16 * i + 4 * k + 1];
	lrg_condition_set_pose (self->condition, pose, n, self->gravity);
}

void
_lrg_wound_cloth_advance (WoundCloth *self,
                          gdouble     dt,
                          gdouble     drying,
                          gdouble    *out_dripped,
                          gfloat     *out_at)
{
	const gfloat     *area = self->shape->level->area;
	const guint       n = self->shape->level->n;
	const gfloat      solids = (gfloat) _lrg_wound_settings_k (self->settings, WOUND_K_SOLIDS);
	const gfloat      gel = (gfloat) _lrg_wound_settings_k (self->settings, WOUND_K_GEL_TIME);
	LrgConditionTraits traits;
	gfloat            hold;
	gfloat            off;               /* outwards: the other side lies on somebody */
	const gfloat      critical = MAX (0.25f * self->hold, 5e-3f);
	const gfloat      uptake2 = (gfloat) (self->traits.uptake * self->traits.uptake);
	LrgConditionFlows flows;
	gfloat           *runs;
	gfloat           *water;
	gfloat           *solid;
	gfloat           *age;
	gdouble           dried = 0.0;
	gfloat            lowest = G_MAXFLOAT;
	gfloat            most_there = 0.0f;
	guint             i;

	*out_dripped = 0.0;
	/* cloth is worked out twenty times a second */
	self->owed += dt > 0.0 ? dt : 0.0;
	if (self->owed < 0.05 - 1e-4)
		return;
	if (!self->apart)
		_lrg_wound_cloth_hand_over (self);
	dt = self->owed;
	self->owed = 0.0;
	off = (gfloat) (drying * dt);
	/* the water in it takes the room of blood, which goes further, and it dries as well */
	traits = self->traits;
	{
		const gfloat damp = damp_share (self);

		hold = self->hold * (1.0f - 0.75f * damp);
		traits.capacity = MAX (traits.capacity * (1.0f - 0.75f * damp), 1e-3);
		traits.spread *= 1.0 + 3.0 * damp;
		self->damp = MAX (self->damp - drying * dt, 0.0);
	}
	take_in (self);
	if (!(dt > 0.0) || lrg_condition_get (self->condition, self->runs) + lrg_condition_get (self->condition, self->solid) <= 0.0)
		return;
	self->time += dt;
	memset (&flows, 0, sizeof flows);
	/* a trace that has nowhere to go has not to be asked about */
	if (lrg_condition_get (self->condition, self->runs) * lrg_condition_get_area (self->condition) > 1e-7)
		lrg_condition_advance (self->condition, &traits, NULL, 1.0, self->time, &flows);
	runs = _lrg_condition_edit (self->condition, self->runs);
	water = _lrg_condition_edit (self->condition, self->water);
	solid = _lrg_condition_edit (self->condition, self->solid);
	age = _lrg_condition_edit (self->condition, self->age);
	if (runs == NULL || water == NULL || solid == NULL || age == NULL)
		return;
	for (i = 0; i < n; i++)
	{
		const gfloat had = solid[i];
		gfloat       held;
		gfloat       wet;
		gfloat       out;

		if (runs[i] <= 0.0f && solid[i] <= 0.0f)
			continue;
		if (flows.dripped > 0.0 && runs[i] > 0.2f * (gfloat) traits.capacity)
			lowest = MIN (lowest, height_of (self, i));
		if (had <= 0.0f)
			age[i] = 0.0f;
		/* threads keep their part; and with time all of it sets */
		held = solid[i] / solids;
		if (runs[i] > 0.0f)
		{
			const gfloat room = MAX (hold - held, 0.0f);
			const gfloat set = age[i] > 0.3f * gel ? 1.0f - expf (-(gfloat) dt * 3.0f * age[i] / (gel * gel)) : 0.0f;
			/* no faster than it drinks */
			const gfloat sip = sqrtf (held * held + uptake2 * (gfloat) dt) - held;
			gfloat       stays = MIN (runs[i], MIN (sip, room));

			stays += (runs[i] - stays) * set;
			runs[i] -= stays;
			water[i] += stays * (1.0f - solids);
			solid[i] += stays * solids;
		}
		age[i] = had > 0.0f ? age[i] * had / solid[i] + (gfloat) dt : (gfloat) dt;
		/* into the air, first of what has set */
		wet = water[i] + runs[i] * (1.0f - solids);
		out = off * MIN (1.0f, wet / critical);
		out = MIN (out, wet);
		if (wet - out < DRY_WATER)
			out = wet;
		dried += out * area[i];
		if (out <= water[i])
			water[i] -= out;
		else
		{
			const gfloat more = MIN ((out - water[i]) / (1.0f - solids), runs[i]);

			water[i] = 0.0f;
			runs[i] -= more;
			solid[i] += more * solids;
		}
	}
	/* traces of what runs that the condition gave up as dry: their solids stay */
	if (flows.dried > 0.0)
	{
		guint most = 0;

		for (i = 1; i < n; i++)
			if (solid[i] > solid[most])
				most = i;
		solid[most] += (gfloat) (flows.dried * solids) / area[most];
	}
	_lrg_condition_edited (self->condition, self->runs);
	_lrg_condition_edited (self->condition, self->water);
	_lrg_condition_edited (self->condition, self->solid);
	_lrg_condition_edited (self->condition, self->age);
	tell_there (self);
	self->dried += dried + MAX (flows.dried, 0.0) * (1.0 - solids);
	*out_dripped = flows.dripped;
	/* it drips where most comes down, near the lowest edge: there cloth and skin touch */
	for (i = 0; i < n && *out_dripped > 0.0 && lowest < G_MAXFLOAT; i++)
		if (runs[i] > 0.0f)
		{
			const gfloat there = runs[i] * expf (-(height_of (self, i) - lowest) / 0.05f);

			if (there > most_there)
			{
				most_there = there;
				memcpy (out_at, self->shape->level->position + 3 * i, 3 * sizeof (gfloat));
			}
		}
	for (i = 0; i < n && *out_dripped > 0.0 && most_there <= 0.0f; i++)
		if (solid[i] > 0.0f && height_of (self, i) < lowest)
		{
			/* what it dripped from has nothing left */
			lowest = height_of (self, i);
			memcpy (out_at, self->shape->level->position + 3 * i, 3 * sizeof (gfloat));
		}
}

void
_lrg_wound_cloth_pass (WoundCloth *self,
                       WoundCloth *over,
                       gdouble     dt)
{
	const gfloat *position = self->shape->level->position;
	const gfloat *area = self->shape->level->area;
	const gfloat *area2 = over->shape->level->area;
	gfloat       *runs;
	gfloat       *to;
	const gfloat  rate = over->tight ? 0.0f : (gfloat) (1.0 - exp (-dt / 8.0));     /* threads that touch here and there: a guess */
	gboolean      any = FALSE;
	guint         i;

	if (rate <= 0.0f || lrg_condition_get (self->condition, self->runs) <= 0.0)
		return;
	if (self->over != over->shape)
	{
		/* which spots lie on which, looked for once */
		guint32 k;

		self->over = over->shape;
		self->over_spot = g_renew (gint32, self->over_spot, self->shape->level->n);
		for (k = 0; k < self->shape->level->n; k++)
			self->over_spot[k] = -2;
	}
	to = _lrg_condition_edit (over->condition, over->runs);
	runs = _lrg_condition_edit (self->condition, self->runs);
	if (runs == NULL || to == NULL)
		return;
	for (i = 0; i < self->shape->level->n; i++)
	{
		const gfloat threshold = 0.25f * (gfloat) self->traits.capacity;
		gfloat       goes;
		gint         j;

		if (runs[i] <= threshold)
			continue;
		j = self->over_spot[i];
		if (j == -2)
			j = self->over_spot[i] = self->shape == over->shape ? (gint) i : near_by (over->shape, position + 3 * i, 0.025f);
		if (j < 0)
			continue;
		goes = (runs[i] - threshold) * rate * CLAMP (1.0f - to[j] / (gfloat) over->traits.capacity, 0.0f, 1.0f);
		if (!(goes > 0.0f))
			continue;
		runs[i] -= goes;
		to[j] += goes * area[i] / area2[j];
		any = TRUE;
	}
	if (any)
	{
		_lrg_condition_edited (self->condition, self->runs);
		_lrg_condition_edited (over->condition, over->runs);
	}
}

/* Straight above where the skin has it. */
static void
put_on (WoundCloth   *self,
        const gfloat *rest,
        gfloat       *out)
{
	const gint    i = nearest (self->shape, rest);
	const gfloat *at = self->shape->level->position + 3 * i;
	const gfloat *out_of = self->shape->level->normal + 3 * i;
	gfloat        d = 0.0f;
	guint         k;

	for (k = 0; k < 3; k++)
		d += (rest[k] - at[k]) * out_of[k];
	for (k = 0; k < 3; k++)
		out[k] = rest[k] - d * out_of[k];
}

void
_lrg_wound_cloth_add_graze (WoundCloth   *self,
                            const gfloat *from,
                            const gfloat *to,
                            gdouble       radius,
                            guint32       seed)
{
	const gfloat middle[3] = { 0.5f * (from[0] + to[0]), 0.5f * (from[1] + to[1]), 0.5f * (from[2] + to[2]) };
	Hole        *hole;

	_lrg_wound_cloth_add_hole (self, from, radius, FALSE, seed);
	hole = &g_array_index (self->new_holes, Hole, self->new_holes->len - 1);
	hole->graze = TRUE;
	put_on (self, middle, hole->on[0]);
	put_on (self, to, hole->on[1]);
	hole->length = sqrtf ((to[0] - from[0]) * (to[0] - from[0]) + (to[1] - from[1]) * (to[1] - from[1]) + (to[2] - from[2]) * (to[2] - from[2]));
}

void
_lrg_wound_cloth_add_hole (WoundCloth   *self,
                           const gfloat *rest,
                           gdouble       radius,
                           gboolean      out,
                           guint32       seed)
{
	Hole hole;

	memset (&hole, 0, sizeof hole);
	put_on (self, rest, hole.at);
	memcpy (hole.on[0], hole.at, sizeof hole.at);
	memcpy (hole.on[1], hole.at, sizeof hole.at);
	hole.radius = (gfloat) CLAMP (radius, 5e-4, 0.05);
	hole.out = out;
	hole.seed = seed;
	if (self->new_holes->len < MOST_HOLES)
		g_array_append_val (self->new_holes, hole);
	else
		g_array_index (self->new_holes, Hole, MOST_HOLES - 1) = hole;
}

/* As a furrow, but it is open: what is `graze` of a Hole then is LONG_HOLE. */
void
_lrg_wound_cloth_lengthen_hole (WoundCloth   *self,
                                const gfloat *rest,
                                const gfloat *half,
                                gdouble       by)
{
	Hole  *hole = self->new_holes->len > 0 ? &g_array_index (self->new_holes, Hole, self->new_holes->len - 1) : NULL;
	gfloat from[3];
	gfloat to[3];
	gfloat length = 0.0f;
	gfloat a;
	guint  k;

	if (hole == NULL)
		return;
	for (k = 0; k < 3; k++)
	{
		from[k] = rest[k] - (gfloat) by * half[k];
		to[k] = rest[k] + (gfloat) by * half[k];
		length += half[k] * half[k];
	}
	length = (gfloat) by * sqrtf (length);
	if (!(length > 5e-4f) || !(length < 0.1f))
		return;
	/* as large as a round one: pi a^2 = pi r^2 + 4 r l */
	a = hole->radius;
	hole->radius = MAX ((sqrtf (16.0f * length * length + 4.0f * (gfloat) (G_PI * G_PI) * a * a) - 4.0f * length) / (gfloat) (2.0 * G_PI), 5e-4f);
	hole->graze = LONG_HOLE;
	hole->length = 2.0f * length;
	memcpy (hole->on[0], hole->at, sizeof hole->at);
	put_on (self, from, hole->at);
	put_on (self, to, hole->on[1]);
}

/* It lasts as long as nobody pulls it straight. */
void
_lrg_wound_cloth_add_dent (WoundCloth *self,
                           gdouble     depth,
                           gdouble     radius)
{
	Hole *hole = self->new_holes->len > 0 ? &g_array_index (self->new_holes, Hole, self->new_holes->len - 1) : NULL;

	if (hole == NULL || !(depth > 0.0) || !(radius > 0.0))
		return;
	hole->dent = (gfloat) MIN (depth, 0.08);
	hole->wide = (gfloat) CLAMP (radius, 0.005, 0.2);
}

void
_lrg_wound_cloth_get_totals (WoundCloth       *self,
                             WoundClothTotals *totals)
{
	const gdouble area = lrg_condition_get_area (self->condition);
	const gdouble solids = _lrg_wound_settings_k (self->settings, WOUND_K_SOLIDS);
	gdouble       runs = lrg_condition_get (self->condition, self->runs) * area;
	guint         i;
	guint         k;

	for (k = 0; k < 2; k++)
	{
		const Incoming *in = &self->in[k];

		for (i = 0; in->any && in->waits != NULL && i < self->shape->level->n; i++)
			runs += in->waits[i];
		for (i = 0; i < in->n_patches; i++)
			runs += in->patches[i].mass;
	}
	totals->wet = lrg_condition_get (self->condition, self->water) * area + runs * (1.0 - solids);
	totals->solid = lrg_condition_get (self->condition, self->solid) * area + runs * solids;
	totals->dried = self->dried;
}

gdouble
_lrg_wound_cloth_get_area (WoundCloth *self,
                           gdouble     mass)
{
	const gdouble solids = _lrg_wound_settings_k (self->settings, WOUND_K_SOLIDS);
	gdouble       sum = 0.0;
	guint         i;

	for (i = 0; i < self->shape->level->n; i++)
		if (lrg_condition_get_at (self->condition, self->solid, i) / solids + lrg_condition_get_at (self->condition, self->runs, i) > mass)
			sum += self->shape->level->area[i];
	return sum;
}

/* ==========================================================================
 * Its picture
 * ========================================================================== */

static gfloat
noise3 (gfloat  x,
        gfloat  y,
        gfloat  z,
        guint32 seed)
{
	const gfloat fz = floorf (z);
	const gint64 iz = (gint64) fz;
	const gfloat fx = floorf (x);
	const gfloat fy = floorf (y);
	gfloat       u = x - fx;
	gfloat       v = y - fy;
	gfloat       w = z - fz;
	gfloat       sum = 0.0f;
	guint        k;

	u = u * u * (3.0f - 2.0f * u);
	v = v * v * (3.0f - 2.0f * v);
	w = w * w * (3.0f - 2.0f * w);
	for (k = 0; k < 8; k++)
		sum += (k & 1 ? u : 1.0f - u) * (k & 2 ? v : 1.0f - v) * (k & 4 ? w : 1.0f - w)
		       * lrg_hash_unit (lrg_hash_2d (seed + (guint32) (iz + (k >> 2)) * 7919u, (gint64) fx + (k & 1), (gint64) fy + (k >> 1 & 1)));
	return 2.0f * sum - 1.0f;
}

/* Three at once, -1 .. 1, for the price of less than one. */
static void
noise_vector (gfloat  x,
              gfloat  y,
              gfloat  z,
              guint32 seed,
              gfloat *out)
{
	const gfloat  fx = floorf (x);
	const gfloat  fy = floorf (y);
	const gfloat  fz = floorf (z);
	const guint32 cx = (guint32) (gint32) fx;
	const guint32 cy = (guint32) (gint32) fy;
	const guint32 cz = (guint32) (gint32) fz;
	gfloat        u = x - fx;
	gfloat        v = y - fy;
	gfloat        w = z - fz;
	guint         k;

	u = u * u * (3.0f - 2.0f * u);
	v = v * v * (3.0f - 2.0f * v);
	w = w * w * (3.0f - 2.0f * w);
	out[0] = out[1] = out[2] = -1.0f;
	for (k = 0; k < 8; k++)
	{
		const gfloat part = (k & 1 ? u : 1.0f - u) * (k & 2 ? v : 1.0f - v) * (k & 4 ? w : 1.0f - w) * (2.0f / 1023.0f);
		guint32      h = seed + (cx + (k & 1)) * 0x8da6b343u + (cy + (k >> 1 & 1)) * 0xd8163841u + (cz + (k >> 2)) * 0xcb1ab31fu;

		h = (h ^ h >> 15) * 0x2c1b3c6du;
		h = (h ^ h >> 12) * 0x297a2d39u;
		h ^= h >> 15;
		out[0] += part * (gfloat) (h & 1023u);
		out[1] += part * (gfloat) (h >> 10 & 1023u);
		out[2] += part * (gfloat) (h >> 20 & 1023u);
	}
}

/* What is seen of each spot now, and which tiles that touches. */
static void
look (WoundCloth *self,
      const Map  *map,
      guint       tiles)
{
	const guint   n = self->shape->level->n;
	const gfloat  solids = (gfloat) _lrg_wound_settings_k (self->settings, WOUND_K_SOLIDS);
	const gfloat  reach = 1.7f * self->shape->spacing + 0.004f;
	const gfloat *position = self->shape->level->position;
	gfloat       *runs = _lrg_condition_edit (self->condition, self->runs);
	gfloat       *water = _lrg_condition_edit (self->condition, self->water);
	gfloat       *solid = _lrg_condition_edit (self->condition, self->solid);
	gfloat       *age = _lrg_condition_edit (self->condition, self->age);
	gfloat        low[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
	gfloat        high[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	guint         i;
	guint         k;
	guint         t;
	g_autoptr(GArray) changed = g_array_new (FALSE, FALSE, sizeof (guint32));

	if (runs == NULL || age == NULL || water == NULL || solid == NULL)
		return;
	if (self->shown == NULL)
		self->shown = g_new0 (gfloat, 3 * n);
	for (i = 0; i < n; i++)
	{
		gfloat *was = self->shown + 3 * i;
		gfloat  mass = self->bloodless ? 0.0f : solid[i] / solids + runs[i];
		gfloat  wet;
		gfloat  fade;

		if (mass < SEEN && was[0] < SEEN)
			continue;
		wet = mass > 0.0f ? CLAMP ((water[i] / (1.0f - solids) + runs[i]) / mass, 0.0f, 1.0f) : 0.0f;
		fade = (gfloat) lrg_blood_get_fade (self->settings, age[i]);
		if (!self->all_dirty && fabsf (mass - was[0]) < 0.03f * was[0] + 1e-4f && fabsf (wet - was[1]) < 0.03f && fabsf (fade - was[2]) < 0.02f)
			continue;
		was[0] = mass;
		was[1] = wet;
		was[2] = fade;
		g_array_append_val (changed, i);
		for (k = 0; k < 3; k++)
		{
			low[k] = MIN (low[k], position[3 * i + k] - reach);
			high[k] = MAX (high[k], position[3 * i + k] + reach);
		}
	}
	for (t = 0; t < tiles * tiles; t++)
	{
		const gfloat *box = map->box + 6 * t;

		if (self->dirty[t] != 0 || box[0] > box[3] || box[0] > high[0] || box[3] < low[0] || box[1] > high[1] || box[4] < low[1] || box[2] > high[2]
		    || box[5] < low[2])
			continue;
		for (i = 0; i < changed->len; i++)
		{
			const gfloat *q = position + 3 * g_array_index (changed, guint32, i);

			if (q[0] > box[0] - reach && q[0] < box[3] + reach && q[1] > box[1] - reach && q[1] < box[4] + reach && q[2] > box[2] - reach
			    && q[2] < box[5] + reach)
			{
				self->dirty[t] = 1;
				break;
			}
		}
	}
	if (self->all_dirty)
	{
		for (t = 0; t < tiles * tiles; t++)
			for (i = 0; i < self->n_holes; i++)
			{
				const gfloat *box = map->box + 6 * t;
				const gfloat *q = self->holes[i].on[0]; /* the middle; no furrow is longer than some hand widths */
				const gfloat  far = 0.03f + (self->holes[i].graze ? self->holes[i].length : 0.0f) + self->holes[i].wide;

				if (q[0] > box[0] - far && q[0] < box[3] + far && q[1] > box[1] - far && q[1] < box[4] + far && q[2] > box[2] - far
				    && q[2] < box[5] + far)
					self->dirty[t] = 1;
			}
		self->all_dirty = FALSE;
	}
}

/* Blood at a place of the body: mass, wet, fade, mixed from the spots round it. */
static void
blood_at (WoundCloth   *self,
          const gfloat *p,
          gfloat       *out)
{
	const Shape *shape = self->shape;
	const gfloat reach = 1.7f * shape->spacing;
	const gfloat grain = self->skin ? 0.35f : 1.0f;
	gfloat       coarse[3];
	gfloat       small[3];
	gfloat       q[3];
	gfloat       sum = 0.0f;
	gint         b[3][2];
	gint         x, y, z;
	guint        k;

	/* the edge goes by the threads: uneven in the large and in the small */
	noise_vector (p[0] / 0.013f, p[1] / 0.013f, p[2] / 0.013f, 101, coarse);
	noise_vector (p[0] / 0.0030f, p[1] / 0.0030f, p[2] / 0.0030f, 111, small);
	for (k = 0; k < 3; k++)
	{
		q[k] = p[k] + grain * (0.0032f * coarse[k] + 0.0011f * small[k]);
		b[k][0] = bucket_of (shape, (gint) k, q[k] - reach);
		b[k][1] = bucket_of (shape, (gint) k, q[k] + reach);
	}
	out[0] = out[1] = out[2] = 0.0f;
	for (x = b[0][0]; x <= b[0][1]; x++)
		for (y = b[1][0]; y <= b[1][1]; y++)
			for (z = b[2][0]; z <= b[2][1]; z++)
			{
				gint32 i;

				for (i = shape->first[((gsize) x * shape->n[1] + y) * shape->n[2] + z]; i >= 0; i = shape->next[i])
				{
					const gfloat *c = shape->level->position + 3 * i;
					const gfloat  d = ((c[0] - q[0]) * (c[0] - q[0]) + (c[1] - q[1]) * (c[1] - q[1]) + (c[2] - q[2]) * (c[2] - q[2])) / (reach * reach);
					const gfloat *s = self->shown + 3 * i;
					gfloat        w;

					if (d >= 1.0f)
						continue;
					w = (1.0f - d) * (1.0f - d);
					sum += w;
					out[0] += w * s[0];
					out[1] += w * s[0] * s[1];
					out[2] += w * s[0] * s[2];
				}
			}
	if (sum <= 0.0f || out[0] <= 0.0f)
	{
		out[0] = 0.0f;
		return;
	}
	out[1] /= out[0];
	out[2] /= out[0];
	out[0] /= sum;
	/* blood in cloth has an edge: threads are full of it or have none */
	{
		const gfloat edge = self->skin ? 0.03f : 0.30f * self->hold;
		/* thick threads are full here and empty there: a ragged border some
		 * millimetres wide, where thin cotton has a line */
		const gfloat soft = self->skin ? 1.1f : 1.1f + 1.6f * CLAMP ((gfloat) self->traits.thickness / 7e-4f - 0.3f, 0.0f, 1.0f);
		const gfloat fray = self->skin ? 0.0f : 0.35f * small[0] * edge * (soft - 1.1f);
		const gfloat t = CLAMP ((out[0] + fray - 0.45f * edge) / (soft * edge), 0.0f, 1.0f);

		out[0] *= t * t * (3.0f - 2.0f * t);
	}
}

static gfloat
far_from (const gfloat *p,
          const gfloat *a,
          const gfloat *b,
          gfloat       *out_along)
{
	gfloat ab = 0.0f;
	gfloat ap = 0.0f;
	gfloat sum = 0.0f;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		ab += (b[k] - a[k]) * (b[k] - a[k]);
		ap += (b[k] - a[k]) * (p[k] - a[k]);
	}
	*out_along = ab > 1e-12f ? CLAMP (ap / ab, 0.0f, 1.0f) : 0.0f;
	for (k = 0; k < 3; k++)
		sum += (a[k] + *out_along * (b[k] - a[k]) - p[k]) * (a[k] + *out_along * (b[k] - a[k]) - p[k]);
	return sqrtf (sum);
}

/* How much of a hole is at a place, 0 .. 1: threads that stand into it. */
static gfloat
hole_at (const WoundCloth *self,
         const gfloat     *p,
         gfloat           *out_near,
         gboolean         *out_graze)
{
	gfloat most = 0.0f;
	guint  i;

	*out_near = 0.0f;
	*out_graze = FALSE;
	for (i = 0; i < self->n_holes; i++)
	{
		const Hole  *hole = &self->holes[i];
		const gfloat d[3] = { p[0] - hole->at[0], p[1] - hole->at[1], p[2] - hole->at[2] };
		gfloat       far = sqrtf (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
		gfloat       r = hole->radius;

		if (hole->graze)
		{
			gfloat t = 0.0f;

			far = MIN (far_from (p, hole->at, hole->on[0], &t), far);
			t = 0.5f * t;
			{
				gfloat       u = 0.0f;
				const gfloat other = far_from (p, hole->on[0], hole->on[1], &u);

				if (other < far)
				{
					far = other;
					t = 0.5f + 0.5f * u;
				}
			}
			/* it runs out thin at both ends; a bullet does at its nose */
			if (hole->graze == LONG_HOLE)
				r *= 1.0f - 0.4f * t * t;
			else
				r *= 0.35f + 0.65f * sqrtf (MAX (4.0f * t * (1.0f - t), 0.0f));
		}

		if (far > 5.0f * r)
			continue;
		/* a tear along and across the threads where it came out */
		r *= 1.0f + 0.30f * noise3 (p[0] / (0.5f * r), p[1] / (0.5f * r), p[2] / (0.5f * r), hole->seed);
		if (hole->out)
			r *= 1.0f + 0.7f * MAX (1.0f - 5.0f * fabsf (d[1]) / MAX (far, 1e-5f), 0.0f);
		{
			const gfloat here = CLAMP ((r - far) / (0.25f * r) + 0.5f, 0.0f, 1.0f);

			if (here > most)
			{
				most = here;
				*out_graze = hole->graze == TRUE;
			}
		}
		*out_near = MAX (*out_near, CLAMP (1.6f - far / (1.25f * r), 0.0f, 1.0f));
	}
	return most;
}

/* How deep it is pressed in at a place, m: a tent of cloth, with folds that run from its
 * tip (their number and depth: by eye beside photographs of vests that held). */
static gfloat
dent_at (const WoundCloth *self,
         const gfloat     *p)
{
	gfloat deep = 0.0f;
	guint  i;
	guint  k;

	for (i = 0; i < self->n_holes; i++)
	{
		const Hole *hole = &self->holes[i];
		gfloat      d[3];
		gfloat      far = 0.0f;
		gfloat      t;

		if (hole->dent <= 0.0f)
			continue;
		for (k = 0; k < 3; k++)
		{
			d[k] = p[k] - hole->at[k];
			far += d[k] * d[k];
		}
		far = sqrtf (far);
		t = far / hole->wide;
		if (t >= 1.0f)
			continue;
		{
			const gfloat turn = atan2f (d[1], fabsf (d[0]) > fabsf (d[2]) ? d[0] : d[2]);
			const gfloat fold = 0.10f * sinf (7.0f * turn + (gfloat) (hole->seed & 63)) * MIN (t * 4.0f, 1.0f) * (1.0f - t);
			const gfloat s = sqrtf (t * t + 0.004f);

			deep = MAX (deep, hole->dent * MAX ((1.0f - s) * (1.0f - s) * (1.0f + 0.5f * s) + fold, 0.0f));
		}
	}
	return deep;
}

/* The mean light of the threads of a tile: what is darker and lighter than it is weave. */
static const gfloat *
mean_of (WoundCloth  *self,
         const Image *from,
         guint        side,
         guint        tx,
         guint        ty)
{
	const guint tiles = side / TILE;
	gfloat     *mean;
	guint       x;
	guint       y;
	guint       k;

	if (self->mean == NULL)
	{
		self->mean = g_new (gfloat, 3 * tiles * tiles);
		for (k = 0; k < 3 * tiles * tiles; k++)
			self->mean[k] = -1.0f;
	}
	mean = self->mean + 3 * (ty * tiles + tx);
	if (mean[0] >= 0.0f)
		return mean;
	mean[0] = mean[1] = mean[2] = 0.0f;
	for (y = 0; y < TILE; y += 2)
		for (x = 0; x < TILE; x += 2)
		{
			const guint8 *b = (const guint8 *) from->data
			                  + 4 * ((gsize) ((ty * TILE + y) * (guint) from->height / side) * from->width + (tx * TILE + x) * (guint) from->width / side);

			for (k = 0; k < 3; k++)
				mean[k] += (gfloat) b[k] / (255.0f * 0.25f * TILE * TILE);
		}
	return mean;
}

/* The normals of a tile, with what is pressed in: the slope of it along both ways of the
 * picture, whose green points against its rows. */
static void
paint_normals (WoundCloth  *self,
               const Map   *map,
               GrlImage    *base_normal,
               guint        side,
               guint        tx,
               guint        ty,
               guint8      *normal)
{
	const Image *from = base_normal != NULL ? grl_image_get_handle (base_normal) : NULL;
	const gint   scale = (gint) (map->side / side);
	guint        x;
	guint        y;
	guint        k;
	guint        turn;

	for (y = 0; y < TILE; y++)
		for (x = 0; x < TILE; x++)
		{
			const gint px = (gint) (tx * TILE + x) * scale + scale / 2;
			const gint py = (gint) (ty * TILE + y) * scale + scale / 2;
			guint8    *out = normal + 4 * (y * TILE + x);
			gfloat     n[3] = { 0.0f, 0.0f, 1.0f };
			gfloat     length;

			if (from != NULL && from->format == PIXELFORMAT_UNCOMPRESSED_R8G8B8A8)
			{
				const guint8 *b = (const guint8 *) from->data
				                  + 4 * ((gsize) ((guint) py * (guint) from->height / map->side) * from->width + (guint) px * (guint) from->width / map->side);

				for (k = 0; k < 3; k++)
					n[k] = (gfloat) b[k] / 127.5f - 1.0f;
				n[2] = MAX (n[2], 0.05f);
			}
			for (turn = 0; turn < 2; turn++)
			{
				const gint     dx = turn == 0 ? scale : 0;
				const gint     dy = turn == 1 ? scale : 0;
				const guint16 *a;
				const guint16 *b;
				gfloat         p[3];
				gfloat         q[3];
				gfloat         far = 0.0f;

				if (px < dx || py < dy || px + dx >= (gint) map->side || py + dy >= (gint) map->side)
					continue;
				a = map->place + 3 * ((gsize) (py - dy) * map->side + (guint) (px - dx));
				b = map->place + 3 * ((gsize) (py + dy) * map->side + (guint) (px + dx));
				if (a[0] == 0xffff || b[0] == 0xffff)
					continue;
				for (k = 0; k < 3; k++)
				{
					p[k] = map->low[k] + (gfloat) a[k] / 65534.0f * map->size[k];
					q[k] = map->low[k] + (gfloat) b[k] / 65534.0f * map->size[k];
					far += (q[k] - p[k]) * (q[k] - p[k]);
				}
				far = sqrtf (far);
				if (far > 1e-5f && far < 0.02f)
				{
					/* its height falls by how deep it is */
					const gfloat slope = CLAMP ((dent_at (self, p) - dent_at (self, q)) / far, -2.0f, 2.0f);

					n[turn] += (turn == 0 ? -slope : slope) * n[2];
				}
			}
			length = sqrtf (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
			for (k = 0; k < 3; k++)
				out[k] = (guint8) (CLAMP (0.5f + 0.5f * n[k] / length, 0.0f, 1.0f) * 255.0f + 0.5f);
			out[3] = 255;
		}
}

/* A tile of the picture; @orm: a quarter as many, if any. */
static void
paint_tile (WoundCloth  *self,
            const Map   *map,
            GrlImage    *base,
            GrlImage    *base_orm,
            guint        side,
            guint        tx,
            guint        ty,
            guint8      *color,
            guint8      *orm)
{
	const Image *from = grl_image_get_handle (base);
	const Image *rough = base_orm != NULL ? grl_image_get_handle (base_orm) : NULL;
	const guint  scale = map->side / side;
	const gfloat *mean = mean_of (self, from, side, tx, ty);
	const gfloat  light = MAX ((mean[0] + mean[1] + mean[2]) / 3.0f, 0.02f);
	LrgBloodLook  look_;
	gboolean      dents = FALSE;
	guint         x;
	guint         y;
	guint         k;

	for (k = 0; k < self->n_holes; k++)
		dents |= self->holes[k].dent > 0.0f;
	_lrg_blood_look_init (&look_, self->settings);
	for (y = 0; y < TILE; y++)
		for (x = 0; x < TILE; x++)
		{
			const guint    px = (tx * TILE + x) * scale + scale / 2;
			const guint    py = (ty * TILE + y) * scale + scale / 2;
			const guint8  *b = (const guint8 *) from->data + 4 * ((gsize) (py * (guint) from->height / map->side) * from->width + px * (guint) from->width / map->side);
			const guint16 *at = map->place + 3 * ((gsize) py * map->side + px);
			guint8        *c = color + 4 * (y * TILE + x);
			gfloat         blood[3] = { 0.0f, 0.0f, 0.0f };
			gfloat         p[3];
			gfloat         under[3];
			gfloat         rgb[3];
			gfloat         hole = 0.0f;
			gfloat         close = 0.0f;
			gfloat         deep = 0.0f;
			gboolean       graze = FALSE;

			memcpy (c, b, 4);
			if (at[0] != 0xffff)
			{
				for (k = 0; k < 3; k++)
					p[k] = map->low[k] + (gfloat) at[k] / 65534.0f * map->size[k];
				if (self->shown != NULL)
					blood_at (self, p, blood);
				hole = hole_at (self, p, &close, &graze);
				/* less light gets to where it is pressed in */
				if (dents)
					deep = MIN (dent_at (self, p) / 0.02f, 1.0f);
			}
			if (blood[0] > SEEN || close > 0.0f || deep > 0.0f)
			{
				for (k = 0; k < 3; k++)
				{
					const gfloat v = (gfloat) b[k] / 255.0f;

					under[k] = v <= 0.04045f ? v / 12.92f : powf ((v + 0.055f) / 1.055f, 2.4f);
				}
				_lrg_blood_look_color (&look_, blood[0], blood[1], blood[2], under, rgb);
				if (!self->skin && blood[0] > SEEN)
				{
					/* dyed threads stand in the blood, not under it: however much it is,
					 * they swallow their share of the light, and their weave stays to be
					 * seen (how much of both: guessed) */
					const gfloat dyed = MAX (0.7f - (under[0] + under[1] + under[2]) / 0.9f, 0.0f);
					const gfloat here = ((gfloat) b[0] + (gfloat) b[1] + (gfloat) b[2]) / (3.0f * 255.0f) / light;
					const gfloat weave = CLAMP (here * here, 0.45f, 2.2f);

					for (k = 0; k < 3; k++)
						rgb[k] *= (1.0f - 0.80f * dyed) * (1.0f + (0.25f + 0.75f * MIN (dyed, 1.0f)) * (weave - 1.0f));
				}
				if (deep > 0.0f)
					for (k = 0; k < 3; k++)
						rgb[k] *= 1.0f - 0.45f * deep;
				for (k = 0; k < 3; k++)
				{
					/* a grey ring is wiped off the bullet onto cloth, skin is raw there;
					 * through the hole it is dark */
					const gfloat ring = self->skin ? (k == 0 ? 0.30f : 0.75f) : 0.55f;
					gfloat       v = rgb[k] * (1.0f - ring * close * (1.0f - hole));

					v = v * (1.0f - hole) + hole * (graze ? (k == 0 ? 0.085f : 0.010f) : (k == 0 ? 0.016f : 0.0035f));
					v = v <= 0.0031308f ? 12.92f * v : 1.055f * powf (v, 1.0f / 2.4f) - 0.055f;
					c[k] = (guint8) (CLAMP (v, 0.0f, 1.0f) * 255.0f + 0.5f);
				}
			}
			if (orm != NULL && rough != NULL && x % 2 == 0 && y % 2 == 0)
			{
				const guint8 *r = (const guint8 *) rough->data
				                  + 4 * ((gsize) (py * (guint) rough->height / map->side) * rough->width + px * (guint) rough->width / map->side);
				guint8       *o = orm + 4 * (y / 2 * TILE / 2 + x / 2);
				/* threads that are full shine; on skin it is a film */
				const gfloat  full = CLAMP (blood[0] / (self->skin ? 0.05f : self->hold) - 0.35f, 0.0f, 1.0f) * CLAMP (blood[1] * 1.4f - 0.4f, 0.0f, 1.0f);
				const gfloat  smooth = self->skin ? 0.16f : 0.42f;

				memcpy (o, r, 4);
				o[1] = (guint8) CLAMP ((gfloat) r[1] + full * (smooth * 255.0f - (gfloat) r[1]), 0.0f, 255.0f);
			}
		}
}

static const Map *
map_of (WoundCloth *self)
{
	const Map *map;

	if (self->person == NULL)
		return NULL;
	g_mutex_lock (&shapes);
	make_map (self->shape, self->person, self->part);
	map = self->shape->map;
	g_mutex_unlock (&shapes);
	return map != NULL && !map->twice ? map : NULL;
}

/* Of @side pixels, or as near as its map allows. */
static guint
fitting_side (const Map *map,
              guint      side)
{
	guint s = map->side;

	while (s > side && s % (2 * TILE) == 0)
		s /= 2;
	return s;
}

static gboolean
is_stained (WoundCloth *self)
{
	return self->n_holes > 0 || lrg_condition_get (self->condition, self->solid) > 0.0 || lrg_condition_get (self->condition, self->runs) > 0.0;
}

gboolean
_lrg_wound_cloth_paint (WoundCloth *self,
                        guint       side,
                        guint8     *color)
{
	const Map        *map = map_of (self);
	guint8            tile[4 * TILE * TILE];
	guint             tiles;
	guint             t;
	guint             y;

	if (map == NULL || fitting_side (map, side) != side)
		return FALSE;
	tiles = side / TILE;
	g_free (self->dirty);
	self->dirty = g_new0 (guint8, tiles * tiles);
	self->all_dirty = TRUE;
	if (side == map->side)
		look (self, map, tiles);
	else
		return FALSE;
	for (t = 0; t < tiles * tiles; t++)
	{
		paint_tile (self, map, _lrg_person_get_part_image (self->person, self->part, 0), NULL, side, t % tiles, t / tiles, tile, NULL);
		for (y = 0; y < TILE; y++)
			memcpy (color + 4 * ((gsize) (t / tiles * TILE + y) * side + t % tiles * TILE), tile + 4 * TILE * y, 4 * TILE);
	}
	g_clear_pointer (&self->dirty, g_free);
	self->side = 0;
	return TRUE;
}

/* An image as large as a picture of its part. */
static guint8 *
pixels_of (GrlImage *image,
           guint     side)
{
	guint8 *out;

	if (image == NULL)
		return NULL;
	out = g_malloc (4 * (gsize) side * side);
	{
		const Image *from = grl_image_get_handle (image);

		if (from->format == PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 && from->width == (gint) side && from->height == (gint) side)
		{
			memcpy (out, from->data, 4 * (gsize) side * side);
			return out;
		}
	}
	{
		g_autoptr(GrlImage) copy = grl_image_copy (image);
		Image              *it = grl_image_get_handle (copy);

		if (it->format != PIXELFORMAT_UNCOMPRESSED_R8G8B8A8)
			ImageFormat (it, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
		if (it->width != (gint) side || it->height != (gint) side)
			ImageResize (it, (gint) side, (gint) side);
		memcpy (out, it->data, 4 * (gsize) side * side);
	}
	return out;
}

guint
_lrg_wound_cloth_prepare (WoundCloth *self,
                          guint       side,
                          guint       most)
{
	const Map *map;
	GrlImage  *base;
	GrlImage  *bump;
	GrlImage  *orm;
	guint      fine;
	guint      tiles;
	guint      i;
	guint      done = 0;
	gboolean   dents = FALSE;

	/* one that was washed clean is painted once more, or the last stain stayed for ever */
	if (side == 0 || (!is_stained (self) && self->side == 0))
		return 0;
	map = map_of (self);
	if (map == NULL)
		return 0;
	base = _lrg_person_get_part_image (self->person, self->part, 0);
	bump = _lrg_person_get_part_image (self->person, self->part, 1);
	orm = _lrg_person_get_part_image (self->person, self->part, 2);
	for (i = 0; i < self->n_holes; i++)
		dents |= self->holes[i].dent > 0.0f;
	side = fitting_side (map, MAX (side, TILE));
	fine = map->side / TILE;
	tiles = side / TILE;
	if (self->side != side || (dents && !self->has_normal))
	{
		/* another picture: made whole, and it takes the place of the old one at once, or
		 * the stain would be gone for a moment */
		g_array_set_size (self->painted, 0);
		g_clear_pointer (&self->mean, g_free);
		g_free (self->dirty);
		self->dirty = g_new0 (guint8, fine * fine);
		self->all_dirty = TRUE;
		self->side = side;
		self->turn = 0;
		self->renew = TRUE;
		self->has_orm = orm != NULL;
		self->has_normal = dents;
	}
	if (self->renew)
		most = G_MAXUINT;
	look (self, map, fine);
	/* tiles are counted on the finest picture; each has its turn */
	for (i = 0; i < tiles * tiles && done < most; i++)
	{
		const guint t = (self->turn + i) % (tiles * tiles);
		const guint by = fine / tiles;
		Painted     tile;
		gboolean    dirty = FALSE;
		guint       j;

		for (j = 0; j < by * by; j++)
		{
			guint8 *d = &self->dirty[(t / tiles * by + j / by) * fine + t % tiles * by + j % by];

			dirty |= *d != 0;
			*d = 0;
		}
		if (!dirty)
			continue;
		tile.t = t;
		paint_tile (self, map, base, self->has_orm ? orm : NULL, side, t % tiles, t / tiles, tile.color, tile.orm);
		if (self->has_normal)
			paint_normals (self, map, bump, side, t % tiles, t / tiles, tile.normal);
		g_array_append_val (self->painted, tile);
		done++;
	}
	self->turn = (self->turn + i) % (tiles * tiles);
	return done;
}

typedef void (*BlitFn) (gint, gint, gint, gint, gint, gint, gint, gint, guint, guint);

/* Copies a square between levels of two pictures on the card. */
static void
copy_square (BlitFn       blit,
             const guint *buffers,
             guint        from,
             gint         from_level,
             const gint  *a,
             guint        to,
             gint         to_level,
             const gint  *b)
{
	rlBindFramebuffer (RL_READ_FRAMEBUFFER, buffers[0]);
	rlFramebufferAttach (buffers[0], from, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, from_level);
	rlFramebufferAttach (buffers[1], to, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, to_level);
	rlBindFramebuffer (RL_READ_FRAMEBUFFER, buffers[0]);
	rlBindFramebuffer (RL_DRAW_FRAMEBUFFER, buffers[1]);
	blit (a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3], COLOR_BIT, LINEAR);
}

/* The picture that the garment has when it is clean: a copy on the card of the one all of
 * its kind share, or of @image when that is not to be had. */
static GrlTexture *
clean_picture (WoundCloth      *self,
               BlitFn           blit,
               const guint     *buffers,
               LrgMaterialSlot  slot,
               GrlImage        *image,
               guint            side)
{
	LrgMaterial     *shared = lrg_person_get_part_material (self->person, self->part);
	GrlTexture      *there = shared != NULL ? lrg_material_get_texture (shared, slot) : NULL;
	const Texture2D *from = there != NULL ? grl_texture_get_handle (there) : NULL;
	GrlTexture      *texture;
	gint             level = 0;

	while (from != NULL && (guint) from->width >> level > side)
		level++;
	if (blit != NULL && from != NULL && from->id != 0 && from->format == PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 && from->width == from->height
	    && (guint) from->width >> level == side && level < from->mipmaps)
	{
		static const guint8 dot[4] = { 0, 0, 0, 0 };
		g_autoptr(GrlImage) one = grl_image_new_from_pixels (1, 1, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, dot);
		const gint          all[4] = { 0, 0, (gint) side, (gint) side };
		Texture2D          *handle;

		texture = grl_texture_new_from_image (one);
		if (texture == NULL)
			return NULL;
		handle = grl_texture_get_handle (texture);
		rlUnloadTexture (handle->id);
		handle->id = rlLoadTexture (NULL, (gint) side, (gint) side, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
		handle->width = handle->height = (gint) side;
		handle->mipmaps = 1;
		copy_square (blit, buffers, from->id, level, all, handle->id, 0, all);
	}
	else
	{
		g_autofree guint8  *pixels = pixels_of (image, side);
		g_autoptr(GrlImage) made = NULL;
		guint               i;

		if (pixels == NULL)
		{
			pixels = g_malloc (4 * (gsize) side * side);
			for (i = 0; i < side * side; i++)
				memcpy (pixels + 4 * (gsize) i, "\x80\x80\xff\xff", 4);
		}
		made = grl_image_new_from_pixels ((gint) side, (gint) side, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
		texture = grl_texture_new_from_image (made);
	}
	return texture;
}

/* The smaller levels under @box of the largest one: 4 pixels each are one of the next. */
static void
shrink_box (GrlTexture  *texture,
            BlitFn       blit,
            const guint *buffers,
            const gint  *box)
{
	const Texture2D *handle = grl_texture_get_handle (texture);
	gint             to[4] = { box[0], box[1], box[2], box[3] };
	gint             side = handle->width;
	gint             level;

	if (blit == NULL || handle->mipmaps < 2)
	{
		grl_texture_gen_mipmaps (texture);
		return;
	}
	for (level = 1; level < handle->mipmaps && side > 1; level++)
	{
		gint from[4];
		gint k;

		side /= 2;
		for (k = 0; k < 2; k++)
		{
			to[k] /= 2;
			to[2 + k] = MIN ((to[2 + k] + 1) / 2, side);
			from[k] = 2 * to[k];
			from[2 + k] = 2 * to[2 + k];
		}
		copy_square (blit, buffers, handle->id, level - 1, from, handle->id, level, to);
	}
}

static void
send_tile (GrlTexture   *texture,
           guint         size,
           guint         x,
           guint         y,
           const guint8 *pixels)
{
	rlUpdateTexture (((Texture2D *) grl_texture_get_handle (texture))->id, (gint) (x * size), (gint) (y * size), (gint) size, (gint) size,
	                 RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
}

void
_lrg_wound_cloth_hand_out (WoundCloth *self)
{
	if (!self->renew && self->painted->len == 0)
		return;
	if (self->renew)
	{
		g_array_set_size (self->out.painted, 0);
		self->out.renew = TRUE;
		self->out.side = self->side;
		self->out.has_orm = self->has_orm;
		self->out.has_normal = self->has_normal;
	}
	g_array_append_vals (self->out.painted, self->painted->data, self->painted->len);
	g_array_set_size (self->painted, 0);
	self->renew = FALSE;
}

gboolean
_lrg_wound_cloth_is_new (WoundCloth *self)
{
	return self->out.renew;
}

LrgMaterial *
_lrg_wound_cloth_draw (WoundCloth *self)
{
	guint i;

	if (_lrg_gpu_window_context () == NULL)
		return NULL;
	if (self->window != NULL && self->window != _lrg_gpu_window_context ())
		drop_picture (self);
	if (self->out.renew || (self->out.painted->len > 0 && self->color != NULL))
	{
		static const LrgMaterialSlot slots[3] = { LRG_MATERIAL_SLOT_ALBEDO, LRG_MATERIAL_SLOT_ORM, LRG_MATERIAL_SLOT_NORMAL };
		static const guint           images[3] = { 0, 2, 1 };
		GrlTexture                 **textures[3] = { &self->color, &self->orm, &self->normal };
		const gboolean               wanted[3] = { TRUE, self->out.has_orm, self->out.has_normal };
		const BlitFn                 blit = (BlitFn) rlGetProcAddress ("glBlitFramebuffer");
		const guint                  active = rlGetActiveFramebuffer ();
		const guint                  buffers[2] = { rlLoadFramebuffer (), rlLoadFramebuffer () };
		const guint                  tiles = self->out.side / TILE;
		gint                         box[4] = { G_MAXINT, G_MAXINT, 0, 0 };
		guint                        j;

		if (self->out.renew)
		{
			g_clear_object (&self->material);
			self->material = lrg_material_new_instance (lrg_person_get_part_material (self->person, self->part));
		}
		for (i = 0; i < self->out.painted->len; i++)
		{
			const Painted *tile = &g_array_index (self->out.painted, Painted, i);

			box[0] = MIN (box[0], (gint) (tile->t % tiles * TILE));
			box[1] = MIN (box[1], (gint) (tile->t / tiles * TILE));
			box[2] = MAX (box[2], (gint) ((tile->t % tiles + 1) * TILE));
			box[3] = MAX (box[3], (gint) ((tile->t / tiles + 1) * TILE));
		}
		for (j = 0; j < 3; j++)
		{
			const guint size = j == 1 ? TILE / 2 : TILE;
			const gint  part = j == 1 ? 2 : 1;
			const gint  mine[4] = { box[0] / part, box[1] / part, box[2] / part, box[3] / part };

			if (self->out.renew)
			{
				g_clear_object (textures[j]);
				if (wanted[j])
					*textures[j] = clean_picture (self, blit, buffers, slots[j], _lrg_person_get_part_image (self->person, self->part, images[j]), self->out.side / (guint) part);
			}
			if (*textures[j] == NULL)
				continue;
			for (i = 0; i < self->out.painted->len; i++)
			{
				const Painted *tile = &g_array_index (self->out.painted, Painted, i);

				send_tile (*textures[j], size, tile->t % tiles, tile->t / tiles, j == 0 ? tile->color : j == 1 ? tile->orm : tile->normal);
			}
			if (self->out.renew)
			{
				grl_texture_gen_mipmaps (*textures[j]);
				grl_texture_set_filter (*textures[j], GRL_TEXTURE_FILTER_ANISOTROPIC_8X);
				lrg_material_set_texture (self->material, slots[j], *textures[j]);
			}
			else if (self->out.painted->len > 0)
				shrink_box (*textures[j], blit, buffers, mine);
		}
		rlEnableFramebuffer (active);
		rlUnloadFramebuffer (buffers[0]);
		rlUnloadFramebuffer (buffers[1]);
		rlEnableFramebuffer (active);
		g_array_set_size (self->out.painted, 0);
		self->out.renew = FALSE;
		self->window = _lrg_gpu_window_context ();
	}
	return self->material;
}

gboolean
_lrg_wound_cloth_is_lost (WoundCloth *self)
{
	return self->window != NULL && self->window != _lrg_gpu_window_context ();
}

gboolean
_lrg_wound_cloth_has_news (WoundCloth *self)
{
	return self->out.renew || self->out.painted->len > 0 || (self->window != NULL && self->window != _lrg_gpu_window_context ());
}

LrgMaterial *
_lrg_wound_cloth_get_material (WoundCloth *self)
{
	return self->window != NULL && self->window == _lrg_gpu_window_context () ? self->material : NULL;
}

/* ==========================================================================
 * Saves
 * ========================================================================== */

GVariant *
_lrg_wound_cloth_save (WoundCloth *self)
{
	g_autoptr(GBytes) bytes = NULL;
	gsize             n = 0;
	const guint8     *data;

	_lrg_wound_cloth_hand_over (self);
	take_in (self);
	tell_there (self);
	bytes = lrg_condition_to_bytes (self->condition);
	data = g_bytes_get_data (bytes, &n);
	return g_variant_new ("(yddd@ay@ay)", (guchar) 1, self->dried, self->damp, self->owed, g_variant_new_fixed_array (G_VARIANT_TYPE_BYTE, data, n, 1),
	                      g_variant_new_fixed_array (G_VARIANT_TYPE_BYTE, self->holes, self->n_holes * sizeof (Hole), 1));
}

gboolean
_lrg_wound_cloth_load (WoundCloth *self,
                       GVariant   *variant)
{
	g_autoptr(GVariant) data = NULL;
	g_autoptr(GVariant) holes = NULL;
	g_autoptr(GBytes)   bytes = NULL;
	LrgCondition       *condition;
	const Hole         *hole;
	gconstpointer       raw;
	guchar              version = 0;
	gdouble             dried = 0.0;
	gdouble             damp = 0.0;
	gdouble             owed = 0.0;
	gsize               n = 0;
	gsize               i;
	guint               k;

	g_variant_get (variant, "(yddd@ay@ay)", &version, &dried, &damp, &owed, &data, &holes);
	raw = g_variant_get_fixed_array (holes, &n, 1);
	if (version != 1 || !isfinite (dried) || dried < 0.0 || !isfinite (damp) || damp < 0.0 || !isfinite (owed) || owed < 0.0 || owed > 1e7 || n % sizeof (Hole) != 0 || n / sizeof (Hole) > MOST_HOLES)
		return FALSE;
	hole = raw;
	for (i = 0; i < n / sizeof (Hole); i++)
		for (k = 0; k < G_STRUCT_OFFSET (Hole, out) / sizeof (gfloat); k++)
		{
			gfloat v;

			memcpy (&v, (const guint8 *) &hole[i] + k * sizeof (gfloat), sizeof v);
			if (!isfinite (v) || fabsf (v) > 1e4f)
				return FALSE;
		}
	bytes = g_variant_get_data_as_bytes (data);
	condition = lrg_condition_new_from_bytes (self->kinds, self->shape->surface, 0.0, bytes, NULL);
	if (condition == NULL)
		return FALSE;
	run_slowly (condition);
	lrg_condition_free (self->condition);
	self->condition = condition;
	self->time = lrg_condition_get_time (condition);
	self->dried = dried;
	self->damp = damp;
	self->owed = owed;
	if (n > 0)
		memcpy (self->holes, raw, n);
	self->n_holes = (guint) (n / sizeof (Hole));
	self->all_dirty = TRUE;
	tell_there (self);
	_lrg_wound_cloth_hand_over (self);
	return TRUE;
}
