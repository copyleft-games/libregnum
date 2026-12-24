/* lrg-sprite-baker.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSpriteBaker: options, clips and directions, the framing all images
 * share, and the bake: pose, render, stabilize, colour, one palette, sheet.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_ATLAS

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "lrg-sprite-baker.h"
#include "lrg-sprite-baker-private.h"
#include "lrg-sheet-file-private.h"
#include "lrg-sprite-animation.h"
#include "lrg-sprite-sheet-builder.h"
#include "../scene/lrg-obj-writer.h"
#include "../lrg-log.h"

/* the rate of a clip that names neither frames nor a rate */
#define DEFAULT_FPS (10.0f)

/* the most frames of one clip */
#define MAX_CLIP_FRAMES (4096)

/* the most pixels of a sheet: 8192 x 8192, which take about 4.5 GiB to bake */
#define MAX_SHEET_PIXELS ((gsize) 1 << 26)

/* sides of the sheet beyond which one animation per row is given up; every
 * graphics card has textures of this size */
#define MAX_ROW_LAYOUT (8192)

/* memory the samples of all threads together may take */
#define MAX_SAMPLE_BYTES ((gsize) 1 << 31)

/* progress when the frames are measured, and when they are drawn */
#define FRAMED (0.1)
#define DRAWN  (0.8)

/* faster than this is no animation */
#define MAX_FPS (1000.0f)

/* movement of a repeating clip below this part of the model is not travel */
#define TRAVEL_MIN (0.03f)

typedef struct
{
	gchar            *name;
	gchar            *source;
	LrgAnimationClip *clip;       /* nullable */
	guint             n_frames;   /* 0: from the length */
	gfloat            fps;        /* 0: from the length */
	gboolean          loop;
} Clip;

/* what lrg_sprite_baker_set_slot_*() asked for */
typedef struct
{
	LrgMaterial  *material;
	BakerTexture *texture;
	gfloat        priority;
} Slot;

struct _LrgSpriteBaker
{
	GObject       parent_instance;

	BakerOptions  options;
	BakerSource  *source;
	GPtrArray    *clips;         /* Clip */
	GHashTable   *slots;         /* slot -> Slot */

	guint         n_directions;
	gfloat       *angles;        /* explicit directions, nullable */

	gboolean      has_pivot;
	gfloat        pivot[3];
	GBytes       *palette;       /* given, nullable */

	gboolean      baking;        /* pose functions and handlers may not change us */

	/* the last bake */
	GrlImage     *image;
	GrlImage     *normal_image;
	GrlImage     *emissive_image;
	GBytes       *used_palette;
	gint          width;
	gint          height;
	gint          pivot_x;
	gint          pivot_y;
	gfloat        scale;
	GPtrArray    *warnings;      /* of strings, ends with NULL */

	/* where it was saved */
	gchar        *image_path;
	gchar        *normal_path;
	gchar        *emissive_path;
};

enum
{
	PROP_0,
	PROP_VIEW,
	PROP_PITCH,
	PROP_DIRECTION_OFFSET,
	PROP_FRONT,
	PROP_FRAME_WIDTH,
	PROP_FRAME_HEIGHT,
	PROP_PIXELS_PER_UNIT,
	PROP_MARGIN,
	PROP_SUPERSAMPLE,
	PROP_COVERAGE,
	PROP_BANDS,
	PROP_CONTRAST,
	PROP_HUE_SHIFT,
	PROP_SHADOWS,
	PROP_DITHER,
	PROP_OUTLINE,
	PROP_OUTLINE_COLOR,
	PROP_OUTLINE_TINT,
	PROP_DEPTH_EDGES,
	PROP_NORMAL_EDGES,
	PROP_OBJECT_EDGES,
	PROP_PALETTE_SIZE,
	PROP_PIXEL_LOCK,
	PROP_SNAP_DETAILS,
	PROP_IN_PLACE,
	PROP_STABILIZE,
	PROP_CLEANUP,
	PROP_NORMAL_MAP,
	PROP_EMISSIVE_MAP,
	PROP_COLUMNS,
	PROP_PADDING,
	PROP_THREADS,
	N_PROPS
};

enum
{
	SIGNAL_PROGRESS,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (LrgSpriteBaker, lrg_sprite_baker, G_TYPE_OBJECT)

G_DEFINE_QUARK (lrg-sprite-baker-error-quark, lrg_sprite_baker_error)

#define DEFINE_ENUM(TypeName, type_name, VALUES)                                   \
GType                                                                              \
type_name##_get_type (void)                                                        \
{                                                                                  \
	static gsize type_id = 0;                                                      \
                                                                                   \
	if (g_once_init_enter (&type_id))                                              \
	{                                                                              \
		GType id = g_enum_register_static (g_intern_static_string (TypeName), VALUES); \
                                                                                   \
		g_once_init_leave (&type_id, id);                                          \
	}                                                                              \
	return (GType) type_id;                                                        \
}

static const GEnumValue error_values[] = {
	{ LRG_SPRITE_BAKER_ERROR_EMPTY, "LRG_SPRITE_BAKER_ERROR_EMPTY", "empty" },
	{ LRG_SPRITE_BAKER_ERROR_CLIP, "LRG_SPRITE_BAKER_ERROR_CLIP", "clip" },
	{ LRG_SPRITE_BAKER_ERROR_SIZE, "LRG_SPRITE_BAKER_ERROR_SIZE", "size" },
	{ LRG_SPRITE_BAKER_ERROR_PALETTE, "LRG_SPRITE_BAKER_ERROR_PALETTE", "palette" },
	{ LRG_SPRITE_BAKER_ERROR_SOURCE, "LRG_SPRITE_BAKER_ERROR_SOURCE", "source" },
	{ 0, NULL, NULL }
};

static const GEnumValue view_values[] = {
	{ LRG_SPRITE_BAKER_VIEW_SIDE, "LRG_SPRITE_BAKER_VIEW_SIDE", "side" },
	{ LRG_SPRITE_BAKER_VIEW_THREE_QUARTER, "LRG_SPRITE_BAKER_VIEW_THREE_QUARTER", "three-quarter" },
	{ LRG_SPRITE_BAKER_VIEW_ISOMETRIC, "LRG_SPRITE_BAKER_VIEW_ISOMETRIC", "isometric" },
	{ LRG_SPRITE_BAKER_VIEW_TOP_DOWN, "LRG_SPRITE_BAKER_VIEW_TOP_DOWN", "top-down" },
	{ LRG_SPRITE_BAKER_VIEW_CUSTOM, "LRG_SPRITE_BAKER_VIEW_CUSTOM", "custom" },
	{ 0, NULL, NULL }
};

DEFINE_ENUM ("LrgSpriteBakerError", lrg_sprite_baker_error, error_values)
DEFINE_ENUM ("LrgSpriteBakerView", lrg_sprite_baker_view, view_values)

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
clip_free (gpointer data)
{
	Clip *clip = data;

	g_free (clip->name);
	g_free (clip->source);
	g_clear_object (&clip->clip);
	g_free (clip);
}

static void
slot_free (gpointer data)
{
	Slot *slot = data;

	g_clear_object (&slot->material);
	g_clear_pointer (&slot->texture, _lrg_baker_texture_unref);
	g_free (slot);
}

static void
forget_paths (LrgSpriteBaker *self)
{
	g_clear_pointer (&self->image_path, g_free);
	g_clear_pointer (&self->normal_path, g_free);
	g_clear_pointer (&self->emissive_path, g_free);
}

static void
forget_results (LrgSpriteBaker *self)
{
	forget_paths (self);
	g_ptr_array_set_size (self->warnings, 0);
	g_ptr_array_add (self->warnings, NULL);
	g_clear_object (&self->image);
	g_clear_object (&self->normal_image);
	g_clear_object (&self->emissive_image);
	g_clear_pointer (&self->used_palette, g_bytes_unref);
	self->scale = 0.0f;
	self->width = self->height = self->pivot_x = self->pivot_y = 0;
}

static void
lrg_sprite_baker_finalize (GObject *object)
{
	LrgSpriteBaker *self = LRG_SPRITE_BAKER (object);

	forget_results (self);
	g_ptr_array_unref (self->warnings);
	g_clear_pointer (&self->source, _lrg_baker_source_free);
	g_ptr_array_unref (self->clips);
	g_hash_table_unref (self->slots);
	g_free (self->angles);
	g_clear_pointer (&self->palette, g_bytes_unref);
	G_OBJECT_CLASS (lrg_sprite_baker_parent_class)->finalize (object);
}

static void
lrg_sprite_baker_get_property (GObject    *object,
                               guint       prop_id,
                               GValue     *value,
                               GParamSpec *pspec)
{
	const BakerOptions *o = &LRG_SPRITE_BAKER (object)->options;

	switch (prop_id)
	{
	case PROP_VIEW:             g_value_set_enum (value, o->view); break;
	case PROP_PITCH:            g_value_set_float (value, o->pitch); break;
	case PROP_DIRECTION_OFFSET: g_value_set_float (value, o->direction_offset); break;
	case PROP_FRONT:            g_value_set_float (value, o->front); break;
	case PROP_FRAME_WIDTH:      g_value_set_uint (value, o->frame_width); break;
	case PROP_FRAME_HEIGHT:     g_value_set_uint (value, o->frame_height); break;
	case PROP_PIXELS_PER_UNIT:  g_value_set_float (value, o->pixels_per_unit); break;
	case PROP_MARGIN:           g_value_set_uint (value, o->margin); break;
	case PROP_SUPERSAMPLE:      g_value_set_uint (value, o->supersample); break;
	case PROP_COVERAGE:         g_value_set_float (value, o->coverage); break;
	case PROP_BANDS:            g_value_set_uint (value, o->bands); break;
	case PROP_CONTRAST:         g_value_set_float (value, o->contrast); break;
	case PROP_HUE_SHIFT:        g_value_set_float (value, o->hue_shift); break;
	case PROP_SHADOWS:          g_value_set_boolean (value, o->shadows); break;
	case PROP_DITHER:           g_value_set_float (value, o->dither); break;
	case PROP_OUTLINE:          g_value_set_enum (value, o->outline); break;
	case PROP_OUTLINE_COLOR:    g_value_set_boxed (value, &o->outline_color); break;
	case PROP_OUTLINE_TINT:     g_value_set_float (value, o->outline_tint); break;
	case PROP_DEPTH_EDGES:      g_value_set_float (value, o->depth_edges); break;
	case PROP_NORMAL_EDGES:     g_value_set_float (value, o->normal_edges); break;
	case PROP_OBJECT_EDGES:     g_value_set_boolean (value, o->object_edges); break;
	case PROP_PALETTE_SIZE:     g_value_set_uint (value, o->palette_size); break;
	case PROP_PIXEL_LOCK:       g_value_set_boolean (value, o->pixel_lock); break;
	case PROP_SNAP_DETAILS:     g_value_set_boolean (value, o->snap_details); break;
	case PROP_IN_PLACE:         g_value_set_boolean (value, o->in_place); break;
	case PROP_STABILIZE:        g_value_set_boolean (value, o->stabilize); break;
	case PROP_CLEANUP:          g_value_set_boolean (value, o->cleanup); break;
	case PROP_NORMAL_MAP:       g_value_set_boolean (value, o->normal_map); break;
	case PROP_EMISSIVE_MAP:     g_value_set_boolean (value, o->emissive_map); break;
	case PROP_COLUMNS:          g_value_set_uint (value, o->columns); break;
	case PROP_PADDING:          g_value_set_uint (value, o->padding); break;
	case PROP_THREADS:          g_value_set_uint (value, o->threads); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_sprite_baker_set_property (GObject      *object,
                               guint         prop_id,
                               const GValue *value,
                               GParamSpec   *pspec)
{
	BakerOptions *o = &LRG_SPRITE_BAKER (object)->options;

	g_return_if_fail (!LRG_SPRITE_BAKER (object)->baking);

	switch (prop_id)
	{
	case PROP_VIEW:
	{
		static const gfloat pitches[] = { 0.0f, 40.0f, 30.0f, 90.0f };

		o->view = g_value_get_enum (value);
		if ((guint) o->view < G_N_ELEMENTS (pitches) && o->pitch != pitches[o->view])
		{
			o->pitch = pitches[o->view];
			g_object_notify_by_pspec (object, properties[PROP_PITCH]);
		}
		break;
	}
	case PROP_PITCH:
		if (o->pitch != g_value_get_float (value))
		{
			o->pitch = g_value_get_float (value);
			o->view = LRG_SPRITE_BAKER_VIEW_CUSTOM;
			g_object_notify_by_pspec (object, properties[PROP_VIEW]);
		}
		break;
	case PROP_DIRECTION_OFFSET: o->direction_offset = g_value_get_float (value); break;
	case PROP_FRONT:            o->front = g_value_get_float (value); break;
	case PROP_FRAME_WIDTH:      o->frame_width = g_value_get_uint (value); break;
	case PROP_FRAME_HEIGHT:     o->frame_height = g_value_get_uint (value); break;
	case PROP_PIXELS_PER_UNIT:  o->pixels_per_unit = g_value_get_float (value); break;
	case PROP_MARGIN:           o->margin = g_value_get_uint (value); break;
	case PROP_SUPERSAMPLE:      o->supersample = g_value_get_uint (value); break;
	case PROP_COVERAGE:         o->coverage = g_value_get_float (value); break;
	case PROP_BANDS:            o->bands = g_value_get_uint (value); break;
	case PROP_CONTRAST:         o->contrast = g_value_get_float (value); break;
	case PROP_HUE_SHIFT:        o->hue_shift = g_value_get_float (value); break;
	case PROP_SHADOWS:          o->shadows = g_value_get_boolean (value); break;
	case PROP_DITHER:           o->dither = g_value_get_float (value); break;
	case PROP_OUTLINE:          o->outline = g_value_get_enum (value); break;
	case PROP_OUTLINE_COLOR:
		if (g_value_get_boxed (value) != NULL)
			o->outline_color = *(const GrlColor *) g_value_get_boxed (value);
		break;
	case PROP_OUTLINE_TINT:     o->outline_tint = g_value_get_float (value); break;
	case PROP_DEPTH_EDGES:      o->depth_edges = g_value_get_float (value); break;
	case PROP_NORMAL_EDGES:     o->normal_edges = g_value_get_float (value); break;
	case PROP_OBJECT_EDGES:     o->object_edges = g_value_get_boolean (value); break;
	case PROP_PALETTE_SIZE:     o->palette_size = g_value_get_uint (value); break;
	case PROP_PIXEL_LOCK:       o->pixel_lock = g_value_get_boolean (value); break;
	case PROP_SNAP_DETAILS:     o->snap_details = g_value_get_boolean (value); break;
	case PROP_IN_PLACE:         o->in_place = g_value_get_boolean (value); break;
	case PROP_STABILIZE:        o->stabilize = g_value_get_boolean (value); break;
	case PROP_CLEANUP:          o->cleanup = g_value_get_boolean (value); break;
	case PROP_NORMAL_MAP:       o->normal_map = g_value_get_boolean (value); break;
	case PROP_EMISSIVE_MAP:     o->emissive_map = g_value_get_boolean (value); break;
	case PROP_COLUMNS:          o->columns = g_value_get_uint (value); break;
	case PROP_PADDING:          o->padding = g_value_get_uint (value); break;
	case PROP_THREADS:          o->threads = g_value_get_uint (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_sprite_baker_class_init (LrgSpriteBakerClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	GParamFlags   flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_sprite_baker_finalize;
	object_class->get_property = lrg_sprite_baker_get_property;
	object_class->set_property = lrg_sprite_baker_set_property;

	/**
	 * LrgSpriteBaker:view:
	 *
	 * How high the camera stands; sets #LrgSpriteBaker:pitch.
	 *
	 * Since: 0.34
	 */
	properties[PROP_VIEW] =
		g_param_spec_enum ("view", "View", "How high the camera stands", LRG_TYPE_SPRITE_BAKER_VIEW,
		                   LRG_SPRITE_BAKER_VIEW_THREE_QUARTER, flags);

	/**
	 * LrgSpriteBaker:pitch:
	 *
	 * Degrees the camera looks down, 0 from the side, 90 from above.  Setting
	 * it makes the view custom.
	 *
	 * Since: 0.34
	 */
	properties[PROP_PITCH] =
		g_param_spec_float ("pitch", "Pitch", "Degrees the camera looks down", -90.0f, 90.0f, 40.0f, flags);

	/**
	 * LrgSpriteBaker:direction-offset:
	 *
	 * Degrees added to every direction.
	 *
	 * Since: 0.34
	 */
	properties[PROP_DIRECTION_OFFSET] =
		g_param_spec_float ("direction-offset", "Direction offset", "Degrees added to every direction",
		                    -360.0f, 360.0f, 0.0f, flags);

	/**
	 * LrgSpriteBaker:front:
	 *
	 * Where the model's front is: 0 for +Z (glTF), 90 for +X, 180 for -Z (the
	 * forward direction of #LrgEntity3D).
	 *
	 * Since: 0.34
	 */
	properties[PROP_FRONT] =
		g_param_spec_float ("front", "Front", "Yaw of the model's front, 0 is +Z", -360.0f, 360.0f, 0.0f, flags);

	/**
	 * LrgSpriteBaker:frame-width:
	 *
	 * Pixels; 0 finds the smallest that holds every frame, which needs
	 * #LrgSpriteBaker:pixels-per-unit.
	 *
	 * Since: 0.34
	 */
	properties[PROP_FRAME_WIDTH] =
		g_param_spec_uint ("frame-width", "Frame width", "Pixels, 0 to fit the model", 0,
		                   LRG_SPRITE_BAKER_MAX_FRAME_SIZE, 64, flags);

	/**
	 * LrgSpriteBaker:frame-height:
	 *
	 * Pixels; 0 finds the smallest that holds every frame.
	 *
	 * Since: 0.34
	 */
	properties[PROP_FRAME_HEIGHT] =
		g_param_spec_uint ("frame-height", "Frame height", "Pixels, 0 to fit the model", 0,
		                   LRG_SPRITE_BAKER_MAX_FRAME_SIZE, 64, flags);

	/**
	 * LrgSpriteBaker:pixels-per-unit:
	 *
	 * The scale; 0 fills the frame.  Give the same number to several models
	 * to keep their sizes in proportion.
	 *
	 * Since: 0.34
	 */
	properties[PROP_PIXELS_PER_UNIT] =
		g_param_spec_float ("pixels-per-unit", "Pixels per unit", "Scale, 0 to fill the frame", 0.0f,
		                    100000.0f, 0.0f, flags);

	/**
	 * LrgSpriteBaker:margin:
	 *
	 * Empty pixels kept at every side of a frame, beside the outline.
	 *
	 * Since: 0.34
	 */
	properties[PROP_MARGIN] =
		g_param_spec_uint ("margin", "Margin", "Empty pixels around the model", 0, 256, 1, flags);

	/**
	 * LrgSpriteBaker:supersample:
	 *
	 * Samples per pixel along each axis.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SUPERSAMPLE] =
		g_param_spec_uint ("supersample", "Supersample", "Samples per pixel along each axis", 1, 8, 5, flags);

	/**
	 * LrgSpriteBaker:coverage:
	 *
	 * How much of a pixel the model has to cover to fill it.  Lower values
	 * keep thin parts and make shapes fatter.
	 *
	 * Since: 0.34
	 */
	properties[PROP_COVERAGE] =
		g_param_spec_float ("coverage", "Coverage", "Part of a pixel the model must cover", 0.0f, 1.0f, 0.45f,
		                    flags);

	/**
	 * LrgSpriteBaker:bands:
	 *
	 * Levels of light.  1 is flat colour, 2 adds shade, 3 a highlight, more
	 * divide the shade; 0 shades smoothly and leaves the steps to the
	 * palette.
	 *
	 * Since: 0.34
	 */
	properties[PROP_BANDS] =
		g_param_spec_uint ("bands", "Bands", "Levels of light, 0 for smooth", 0, 16, 3, flags);

	/**
	 * LrgSpriteBaker:contrast:
	 *
	 * How much darker the darkest band is.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CONTRAST] =
		g_param_spec_float ("contrast", "Contrast", "How much darker the darkest band is", 0.0f, 1.0f, 0.34f,
		                    flags);

	/**
	 * LrgSpriteBaker:hue-shift:
	 *
	 * How far shade leans to blue-violet and light to yellow.
	 *
	 * Since: 0.34
	 */
	properties[PROP_HUE_SHIFT] =
		g_param_spec_float ("hue-shift", "Hue shift", "Cold shade and warm light", 0.0f, 2.0f, 0.6f, flags);

	/**
	 * LrgSpriteBaker:shadows:
	 *
	 * Whether the model casts shadows on itself.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SHADOWS] =
		g_param_spec_boolean ("shadows", "Shadows", "The model casts shadows on itself", FALSE, flags);

	/**
	 * LrgSpriteBaker:dither:
	 *
	 * Width of the 4x4 ordered pattern between bands, in bands.  The pattern
	 * moves with the body.
	 *
	 * Since: 0.34
	 */
	properties[PROP_DITHER] =
		g_param_spec_float ("dither", "Dither", "Width of the pattern between bands", 0.0f, 1.0f, 0.0f, flags);

	/**
	 * LrgSpriteBaker:outline:
	 *
	 * Where the silhouette's line goes: around it or on its border pixels.
	 * The selective kinds are lines in a dark shade of the colour beside
	 * them, whatever #LrgSpriteBaker:outline-tint is.
	 *
	 * Since: 0.34
	 */
	properties[PROP_OUTLINE] =
		g_param_spec_enum ("outline", "Outline", "Where the silhouette's line goes",
		                   LRG_TYPE_PIXEL_OUTLINE, LRG_PIXEL_OUTLINE_OUTER, flags);

	/**
	 * LrgSpriteBaker:outline-color:
	 *
	 * The colour of lines where #LrgSpriteBaker:outline-tint is 0.
	 *
	 * Since: 0.34
	 */
	properties[PROP_OUTLINE_COLOR] =
		g_param_spec_boxed ("outline-color", "Outline color", "The colour of lines", GRL_TYPE_COLOR, flags);

	/**
	 * LrgSpriteBaker:outline-tint:
	 *
	 * 0 draws lines in #LrgSpriteBaker:outline-color, 1 in a dark shade of
	 * the colour next to them.
	 *
	 * Since: 0.34
	 */
	properties[PROP_OUTLINE_TINT] =
		g_param_spec_float ("outline-tint", "Outline tint", "How much lines take the colour beside them", 0.0f,
		                    1.0f, 0.75f, flags);

	/**
	 * LrgSpriteBaker:depth-edges:
	 *
	 * Draws a line where one part is in front of another by more than this
	 * part of the model's size; 0 for none.
	 *
	 * Since: 0.34
	 */
	properties[PROP_DEPTH_EDGES] =
		g_param_spec_float ("depth-edges", "Depth edges", "Depth step that gets a line, 0 for none", 0.0f, 1.0f,
		                    0.08f, flags);

	/**
	 * LrgSpriteBaker:normal-edges:
	 *
	 * Draws a line where the surface turns by more than this many degrees
	 * from one pixel to the next; 0 for none.
	 *
	 * Since: 0.34
	 */
	properties[PROP_NORMAL_EDGES] =
		g_param_spec_float ("normal-edges", "Normal edges", "Degrees of a crease that gets a line, 0 for none",
		                    0.0f, 180.0f, 0.0f, flags);

	/**
	 * LrgSpriteBaker:object-edges:
	 *
	 * Draws a line between submeshes (glTF: primitives, voxels: parts).
	 *
	 * Since: 0.34
	 */
	properties[PROP_OBJECT_EDGES] =
		g_param_spec_boolean ("object-edges", "Object edges", "Lines between submeshes", FALSE, flags);

	/**
	 * LrgSpriteBaker:palette-size:
	 *
	 * The most colours to extract for all frames together, 0 to keep every
	 * colour.  Colours that hardly differ share an entry, so that a texture's
	 * gradients become clean areas; the palette can be smaller than this.
	 * lrg_sprite_baker_set_palette() takes precedence.
	 *
	 * Since: 0.34
	 */
	properties[PROP_PALETTE_SIZE] =
		g_param_spec_uint ("palette-size", "Palette size", "Colours for all frames, 0 for no limit", 0, 256, 24,
		                   flags);

	/**
	 * LrgSpriteBaker:pixel-lock:
	 *
	 * Moves each frame by less than a pixel so that the body travels in
	 * whole pixels, which keeps its pixels the same while it moves.
	 *
	 * Since: 0.34
	 */
	properties[PROP_PIXEL_LOCK] =
		g_param_spec_boolean ("pixel-lock", "Pixel lock", "The body moves in whole pixels", TRUE, flags);

	/**
	 * LrgSpriteBaker:snap-details:
	 *
	 * Moves submeshes of only a few pixels, such as eyes, by up to half a
	 * pixel so that they cover whole pixels and do not flicker.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SNAP_DETAILS] =
		g_param_spec_boolean ("snap-details", "Snap details", "Small parts cover whole pixels", TRUE, flags);

	/**
	 * LrgSpriteBaker:in-place:
	 *
	 * Takes the steady horizontal travel out of repeating clips.
	 *
	 * Since: 0.34
	 */
	properties[PROP_IN_PLACE] =
		g_param_spec_boolean ("in-place", "In place", "Repeating clips do not travel", TRUE, flags);

	/**
	 * LrgSpriteBaker:stabilize:
	 *
	 * Removes light bands that flip for a single frame.
	 *
	 * Since: 0.34
	 */
	properties[PROP_STABILIZE] =
		g_param_spec_boolean ("stabilize", "Stabilize", "Remove bands that last one frame", TRUE, flags);

	/**
	 * LrgSpriteBaker:cleanup:
	 *
	 * Removes specks: lone pixels, lone bands, lone similar colours.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CLEANUP] =
		g_param_spec_boolean ("cleanup", "Clean up", "Remove lone pixels", TRUE, flags);

	/**
	 * LrgSpriteBaker:normal-map:
	 *
	 * Whether to make the sheet of normals.
	 *
	 * Since: 0.34
	 */
	properties[PROP_NORMAL_MAP] =
		g_param_spec_boolean ("normal-map", "Normal map", "Make a sheet of normals", FALSE, flags);

	/**
	 * LrgSpriteBaker:emissive-map:
	 *
	 * Whether to make the sheet of glowing pixels.
	 *
	 * Since: 0.34
	 */
	properties[PROP_EMISSIVE_MAP] =
		g_param_spec_boolean ("emissive-map", "Emissive map", "Make a sheet of glowing pixels", FALSE, flags);

	/**
	 * LrgSpriteBaker:columns:
	 *
	 * Frames per row of the sheet; 0 for one animation per row when all have
	 * the same length, square-ish otherwise.
	 *
	 * Since: 0.34
	 */
	properties[PROP_COLUMNS] =
		g_param_spec_uint ("columns", "Columns", "Frames per row, 0 to choose", 0, 4096, 0, flags);

	/**
	 * LrgSpriteBaker:padding:
	 *
	 * Empty pixels between frames.
	 *
	 * Since: 0.34
	 */
	properties[PROP_PADDING] =
		g_param_spec_uint ("padding", "Padding", "Empty pixels between frames", 0, 64, 1, flags);

	/**
	 * LrgSpriteBaker:threads:
	 *
	 * Threads to render with, 0 for one per processor.
	 *
	 * Since: 0.34
	 */
	properties[PROP_THREADS] =
		g_param_spec_uint ("threads", "Threads", "Threads, 0 for one per processor", 0, 256, 0, flags);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgSpriteBaker::progress:
	 * @self: the baker
	 * @fraction: 0 .. 1
	 *
	 * Emitted while lrg_sprite_baker_bake() measures, renders and colours the
	 * frames; 1 comes last, with the sheet ready.
	 *
	 * Since: 0.34
	 */
	signals[SIGNAL_PROGRESS] =
		g_signal_new ("progress", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 1, G_TYPE_DOUBLE);
}

static void
lrg_sprite_baker_init (LrgSpriteBaker *self)
{
	BakerOptions *o = &self->options;

	self->warnings = g_ptr_array_new_with_free_func (g_free);
	g_ptr_array_add (self->warnings, NULL);
	o->view = LRG_SPRITE_BAKER_VIEW_THREE_QUARTER;
	o->pitch = 40.0f;
	o->frame_width = o->frame_height = 64;
	o->margin = 1;
	o->supersample = 5;
	o->coverage = 0.45f;
	o->bands = 3;
	o->contrast = 0.34f;
	o->hue_shift = 0.6f;
	o->outline = LRG_PIXEL_OUTLINE_OUTER;
	o->outline_color.r = 26;
	o->outline_color.g = 20;
	o->outline_color.b = 38;
	o->outline_color.a = 255;
	o->outline_tint = 0.75f;
	o->depth_edges = 0.08f;
	o->palette_size = 24;
	o->pixel_lock = TRUE;
	o->snap_details = TRUE;
	o->in_place = TRUE;
	o->stabilize = TRUE;
	o->cleanup = TRUE;
	o->padding = 1;
	self->clips = g_ptr_array_new_with_free_func (clip_free);
	self->slots = g_hash_table_new_full (NULL, NULL, NULL, slot_free);
	self->n_directions = 8;
	lrg_sprite_baker_set_light_direction (self, -0.5f, 0.75f, 0.6f);
}

LrgSpriteBaker *
lrg_sprite_baker_new (void)
{
	return g_object_new (LRG_TYPE_SPRITE_BAKER, NULL);
}

/* ==========================================================================
 * Source
 * ========================================================================== */

static void
take_source (LrgSpriteBaker *self,
             BakerSource    *source)
{
	if (self->baking)
	{
		g_critical ("LrgSpriteBaker: the source cannot change during a bake");
		_lrg_baker_source_free (source);
		return;
	}
	g_clear_pointer (&self->source, _lrg_baker_source_free);
	self->source = source;
}

gboolean
lrg_sprite_baker_set_model_file (LrgSpriteBaker  *self,
                                 const gchar     *path,
                                 GError         **error)
{
	g_autofree gchar           *lower = NULL;
	g_autoptr(LrgGltfGeometry)  geometry = NULL;

	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	lower = g_ascii_strdown (path, -1);
	if (g_str_has_suffix (lower, ".vox") || g_str_has_suffix (lower, ".qb") || g_str_has_suffix (lower, ".rvoxel"))
	{
		g_autoptr(LrgVoxelModel) model = lrg_voxel_model_new_from_file (path, error);

		if (model == NULL)
			return FALSE;
		lrg_sprite_baker_set_voxel_model (self, model, NULL);
		return TRUE;
	}
	if (g_str_has_suffix (lower, ".obj"))
	{
		g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new_from_obj (path, error);

		if (mesh == NULL)
			return FALSE;
		lrg_sprite_baker_set_mesh_data (self, mesh, NULL);
		return TRUE;
	}
	if (!g_str_has_suffix (lower, ".glb") && !g_str_has_suffix (lower, ".gltf"))
	{
		g_set_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_SOURCE,
		             "'%s' is not a .glb, .gltf, .obj, .vox, .qb or .rvoxel file", path);
		return FALSE;
	}
	geometry = lrg_gltf_geometry_new_from_file (path, error);
	if (geometry == NULL)
		return FALSE;
	lrg_sprite_baker_set_gltf (self, geometry);
	return TRUE;
}

void
lrg_sprite_baker_set_gltf (LrgSpriteBaker  *self,
                           LrgGltfGeometry *geometry)
{
	g_return_if_fail (LRG_IS_SPRITE_BAKER (self));
	g_return_if_fail (LRG_IS_GLTF_GEOMETRY (geometry));

	take_source (self, _lrg_baker_source_new_gltf (geometry));
}

gboolean
lrg_sprite_baker_set_model (LrgSpriteBaker  *self,
                            GrlModel        *model,
                            GError         **error)
{
	BakerSource *source;

	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), FALSE);
	g_return_val_if_fail (GRL_IS_MODEL (model), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	source = _lrg_baker_source_new_model (model, error);
	if (source == NULL)
		return FALSE;
	take_source (self, source);
	return TRUE;
}

void
lrg_sprite_baker_set_mesh_data (LrgSpriteBaker    *self,
                                const LrgMeshData *mesh,
                                LrgSkeleton       *skeleton)
{
	g_return_if_fail (LRG_IS_SPRITE_BAKER (self));
	g_return_if_fail (mesh != NULL);
	g_return_if_fail (skeleton == NULL || LRG_IS_SKELETON (skeleton));

	take_source (self, _lrg_baker_source_new_mesh (mesh, skeleton));
}

void
lrg_sprite_baker_set_voxel_model (LrgSpriteBaker *self,
                                  LrgVoxelModel  *model,
                                  LrgSkeleton    *skeleton)
{
	g_return_if_fail (LRG_IS_SPRITE_BAKER (self));
	g_return_if_fail (LRG_IS_VOXEL_MODEL (model));
	g_return_if_fail (skeleton == NULL || LRG_IS_SKELETON (skeleton));

	take_source (self, _lrg_baker_source_new_voxel (model, skeleton));
}

guint
lrg_sprite_baker_set_entity (LrgSpriteBaker *self,
                             LrgEntity3D    *entity)
{
	guint n_parts = 0;

	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), 0);
	g_return_val_if_fail (LRG_IS_ENTITY3D (entity), 0);

	take_source (self, _lrg_baker_source_new_entity (entity, &n_parts));
	return n_parts;
}

void
lrg_sprite_baker_set_pose_func (LrgSpriteBaker         *self,
                                LrgSpriteBakerPoseFunc  func,
                                gpointer                user_data,
                                GDestroyNotify          destroy)
{
	g_return_if_fail (LRG_IS_SPRITE_BAKER (self));
	g_return_if_fail (func != NULL);

	take_source (self, _lrg_baker_source_new_func (func, user_data, destroy));
}

static Slot *
ensure_slot (LrgSpriteBaker *self,
             guint           index)
{
	Slot *slot = g_hash_table_lookup (self->slots, GUINT_TO_POINTER (index));

	if (slot == NULL)
	{
		slot = g_new0 (Slot, 1);
		slot->priority = 1.0f;
		g_hash_table_insert (self->slots, GUINT_TO_POINTER (index), slot);
	}
	return slot;
}

void
lrg_sprite_baker_set_slot_material (LrgSpriteBaker *self,
                                    guint           slot,
                                    LrgMaterial    *material)
{
	g_return_if_fail (LRG_IS_SPRITE_BAKER (self));
	g_return_if_fail (slot < 4096);
	g_return_if_fail (material == NULL || LRG_IS_MATERIAL (material));
	g_return_if_fail (!self->baking);

	g_set_object (&ensure_slot (self, slot)->material, material);
}

void
lrg_sprite_baker_set_slot_image (LrgSpriteBaker *self,
                                 guint           slot,
                                 GrlImage       *image)
{
	Slot *entry;

	g_return_if_fail (LRG_IS_SPRITE_BAKER (self));
	g_return_if_fail (slot < 4096);
	g_return_if_fail (image == NULL || GRL_IS_IMAGE (image));
	g_return_if_fail (!self->baking);

	entry = ensure_slot (self, slot);
	g_clear_pointer (&entry->texture, _lrg_baker_texture_unref);
	if (image != NULL)
		entry->texture = _lrg_baker_texture_new (image);
}

void
lrg_sprite_baker_set_slot_priority (LrgSpriteBaker *self,
                                    guint           slot,
                                    gfloat          priority)
{
	g_return_if_fail (LRG_IS_SPRITE_BAKER (self));
	g_return_if_fail (slot < 4096);
	g_return_if_fail (priority > 0.0f);
	g_return_if_fail (!self->baking);

	ensure_slot (self, slot)->priority = priority;
}

/* ==========================================================================
 * Clips and directions
 * ========================================================================== */

gchar **
lrg_sprite_baker_get_source_clips (LrgSpriteBaker *self)
{
	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), NULL);

	return self->source != NULL ? _lrg_baker_source_list_clips (self->source) : g_new0 (gchar *, 1);
}

static gboolean
add_clip (LrgSpriteBaker   *self,
          const gchar      *name,
          const gchar      *source,
          LrgAnimationClip *animation,
          guint             n_frames,
          gfloat            fps,
          gboolean          loop)
{
	Clip *clip;
	guint i;

	g_return_val_if_fail (!self->baking, FALSE);

	for (i = 0; i < self->clips->len; i++)
		if (strcmp (((const Clip *) g_ptr_array_index (self->clips, i))->name, name) == 0)
			return FALSE;
	clip = g_new0 (Clip, 1);
	clip->name = g_strdup (name);
	clip->source = g_strdup (source);
	if (animation != NULL)
		clip->clip = g_object_ref (animation);
	clip->n_frames = MIN (n_frames, MAX_CLIP_FRAMES);
	clip->fps = fps > 0.0f ? MIN (fps, MAX_FPS) : 0.0f;
	clip->loop = loop;
	g_ptr_array_add (self->clips, clip);
	return TRUE;
}

gboolean
lrg_sprite_baker_add_clip (LrgSpriteBaker *self,
                           const gchar    *name,
                           const gchar    *source,
                           guint           n_frames,
                           gfloat          fps,
                           gboolean        loop)
{
	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), FALSE);
	g_return_val_if_fail (name != NULL && *name != '\0', FALSE);

	return add_clip (self, name, source != NULL ? source : name, NULL, n_frames, fps, loop);
}

gboolean
lrg_sprite_baker_add_animation_clip (LrgSpriteBaker   *self,
                                     const gchar      *name,
                                     LrgAnimationClip *clip,
                                     guint             n_frames,
                                     gfloat            fps)
{
	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), FALSE);
	g_return_val_if_fail (LRG_IS_ANIMATION_CLIP (clip), FALSE);

	if (name == NULL)
		name = lrg_animation_clip_get_name (clip);
	g_return_val_if_fail (name != NULL && *name != '\0', FALSE);

	return add_clip (self, name, name, clip, n_frames, fps,
	                 lrg_animation_clip_get_loop_mode (clip) == LRG_ANIMATION_LOOP_REPEAT
	                 || lrg_animation_clip_get_loop_mode (clip) == LRG_ANIMATION_LOOP_PINGPONG);
}

void
lrg_sprite_baker_clear_clips (LrgSpriteBaker *self)
{
	g_return_if_fail (LRG_IS_SPRITE_BAKER (self));
	g_return_if_fail (!self->baking);

	g_ptr_array_set_size (self->clips, 0);
}

void
lrg_sprite_baker_set_directions (LrgSpriteBaker *self,
                                 guint           n_directions)
{
	g_return_if_fail (LRG_IS_SPRITE_BAKER (self));
	g_return_if_fail (n_directions >= 1 && n_directions <= LRG_SPRITE_BAKER_MAX_DIRECTIONS);
	g_return_if_fail (!self->baking);

	g_clear_pointer (&self->angles, g_free);
	self->n_directions = n_directions;
}

void
lrg_sprite_baker_set_direction_angles (LrgSpriteBaker *self,
                                       const gfloat   *degrees,
                                       guint           n_angles)
{
	gfloat *copy;
	guint   i;

	g_return_if_fail (LRG_IS_SPRITE_BAKER (self));
	g_return_if_fail (!self->baking);
	g_return_if_fail (degrees != NULL);
	g_return_if_fail (n_angles >= 1 && n_angles <= LRG_SPRITE_BAKER_MAX_DIRECTIONS);

	for (i = 0; i < n_angles; i++)
		g_return_if_fail (isfinite (degrees[i]));

	copy = g_memdup2 (degrees, n_angles * sizeof (gfloat));
	g_free (self->angles);
	self->angles = copy;
	self->n_directions = n_angles;
}

guint
lrg_sprite_baker_get_n_directions (LrgSpriteBaker *self)
{
	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), 0);

	return self->n_directions;
}

gfloat
lrg_sprite_baker_get_direction_angle (LrgSpriteBaker *self,
                                      guint           direction)
{
	gfloat angle;

	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), 0.0f);
	g_return_val_if_fail (direction < self->n_directions, 0.0f);

	if (self->angles != NULL)
		angle = self->angles[direction];
	else
	{
		angle = 360.0f * (gfloat) direction / (gfloat) self->n_directions;
		if (self->options.view == LRG_SPRITE_BAKER_VIEW_ISOMETRIC && self->n_directions == 4)
			angle += 45.0f;
	}
	angle = fmodf (angle + self->options.direction_offset, 360.0f);
	return angle < 0.0f ? angle + 360.0f : angle;
}

/* a direction's name before equal ones are told apart */
static gchar *
plain_direction_name (LrgSpriteBaker *self,
                      guint           direction)
{
	static const gchar *const compass[16] = {
		"s", "sse", "se", "ese", "e", "ene", "ne", "nne", "n", "nnw", "nw", "wnw", "w", "wsw", "sw", "ssw"
	};
	gfloat angle;
	gfloat point;

	angle = lrg_sprite_baker_get_direction_angle (self, direction);
	point = angle / 22.5f;
	if (fabsf (point - rintf (point)) < 0.01f)
		return g_strdup (compass[(guint) rintf (point) % 16]);
	return g_strdup_printf ("%03d", (gint) rintf (angle) % 360);
}

gchar *
lrg_sprite_baker_get_direction_name (LrgSpriteBaker *self,
                                     guint           direction)
{
	gchar *name;
	guint  i;

	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), NULL);
	g_return_val_if_fail (direction < self->n_directions, NULL);

	name = plain_direction_name (self, direction);

	/* directions less than a degree apart */
	for (i = 0; i < direction; i++)
	{
		g_autofree gchar *other = plain_direction_name (self, i);

		if (strcmp (other, name) == 0)
		{
			gchar *longer = g_strdup_printf ("%s-%u", name, direction);

			g_free (name);
			return longer;
		}
	}
	return name;
}

/* ==========================================================================
 * Look
 * ========================================================================== */

void
lrg_sprite_baker_set_light_direction (LrgSpriteBaker *self,
                                      gfloat          x,
                                      gfloat          y,
                                      gfloat          z)
{
	gfloat length = sqrtf (x * x + y * y + z * z);

	g_return_if_fail (LRG_IS_SPRITE_BAKER (self));
	g_return_if_fail (length > 0.0f && isfinite (length));
	g_return_if_fail (!self->baking);

	self->options.light[0] = x / length;
	self->options.light[1] = y / length;
	self->options.light[2] = z / length;
}

void
lrg_sprite_baker_set_pivot (LrgSpriteBaker *self,
                            gfloat          x,
                            gfloat          y,
                            gfloat          z)
{
	g_return_if_fail (LRG_IS_SPRITE_BAKER (self));
	g_return_if_fail (isfinite (x) && isfinite (y) && isfinite (z));
	g_return_if_fail (!self->baking);

	self->has_pivot = TRUE;
	self->pivot[0] = x;
	self->pivot[1] = y;
	self->pivot[2] = z;
}

void
lrg_sprite_baker_unset_pivot (LrgSpriteBaker *self)
{
	g_return_if_fail (LRG_IS_SPRITE_BAKER (self));
	g_return_if_fail (!self->baking);

	self->has_pivot = FALSE;
}

gboolean
lrg_sprite_baker_set_palette (LrgSpriteBaker  *self,
                              LrgPalette      *palette,
                              GError         **error)
{
	g_autoptr(GByteArray) rgb = NULL;
	guint                 i;

	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), FALSE);
	g_return_val_if_fail (palette == NULL || LRG_IS_PALETTE (palette), FALSE);
	g_return_val_if_fail (!self->baking, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (palette == NULL)
	{
		g_clear_pointer (&self->palette, g_bytes_unref);
		return TRUE;
	}
	rgb = g_byte_array_new ();
	for (i = 0; i < lrg_palette_get_n_colors (palette); i++)
	{
		GrlColor color;

		if ((gint) i != lrg_palette_get_transparent_index (palette) && lrg_palette_get_color (palette, i, &color)
		    && color.a > 0)
			g_byte_array_append (rgb, &color.r, 3);
	}
	if (rgb->len == 0 || rgb->len > 256 * 3)
	{
		g_set_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_PALETTE,
		             "Sprites take 1 to 256 colours, the palette has %u", rgb->len / 3);
		return FALSE;
	}
	g_clear_pointer (&self->palette, g_bytes_unref);
	self->palette = g_byte_array_free_to_bytes (g_steal_pointer (&rgb));
	return TRUE;
}

/* ==========================================================================
 * Planning a bake
 * ========================================================================== */

/* one clip as it is baked */
typedef struct
{
	const Clip *clip;          /* NULL: the model at rest */
	const gchar *name;
	guint        n_frames;
	gdouble      duration;     /* of the source */
	gfloat       frame_time;   /* seconds each frame shows */
	gboolean     loop;
	gfloat       travel[3];    /* taken out over the clip */
	guint        first;        /* image index of direction 0, frame 0 */
} Take;

typedef struct
{
	LrgSpriteBaker *baker;
	GArray         *takes;       /* Take */
	GArray         *materials;   /* BakerMaterial */
	BakerCamera     base;        /* what every image shares */
	BakerCamera    *cameras;     /* per image */
	BakerPx        *pixels;      /* all images */
	guint           n_images;
	guint           max_frames;
} Bake;

static void
bake_clear (Bake *bake)
{
	g_clear_pointer (&bake->takes, g_array_unref);
	g_clear_pointer (&bake->materials, g_array_unref);
	g_clear_pointer (&bake->cameras, g_free);
	g_clear_pointer (&bake->pixels, g_free);
}

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC (Bake, bake_clear)

/* says once what is missing from the materials of a bake */
static void
warn_about (LrgSpriteBaker *self,
            const gchar    *problem)
{
	guint i;

	if (problem == NULL)
		return;
	for (i = 0; i + 1 < self->warnings->len; i++)
		if (strcmp (g_ptr_array_index (self->warnings, i), problem) == 0)
			return;
	g_ptr_array_insert (self->warnings, (gint) self->warnings->len - 1, g_strdup (problem));
	lrg_warning (LRG_LOG_DOMAIN, "LrgSpriteBaker: %s", problem);
}

/* the source's materials with what set_slot_*() asked for */
static GArray *
make_materials (LrgSpriteBaker *self)
{
	const GArray   *from = _lrg_baker_source_get_materials (self->source);
	GArray         *out = g_array_new (FALSE, TRUE, sizeof (BakerMaterial));
	guint           n = from->len;
	GHashTableIter  iter;
	gpointer        key;
	gpointer        value;
	guint           i;

	g_array_set_clear_func (out, _lrg_baker_material_clear);
	g_hash_table_iter_init (&iter, self->slots);
	while (g_hash_table_iter_next (&iter, &key, NULL))
		n = MAX (n, GPOINTER_TO_UINT (key) + 1);

	/* and a plain one for slots nobody described */
	for (i = 0; i < n + 1; i++)
	{
		BakerMaterial m;

		if (i < from->len)
		{
			m = g_array_index (from, BakerMaterial, i);
			if (m.albedo != NULL)
				_lrg_baker_texture_ref (m.albedo);
			if (m.glow != NULL)
				_lrg_baker_texture_ref (m.glow);
			m.no_albedo = g_strdup (m.no_albedo);
			m.no_glow = g_strdup (m.no_glow);
		}
		else
			_lrg_baker_material_init (&m);
		g_array_append_val (out, m);
	}
	g_hash_table_iter_init (&iter, self->slots);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		const Slot    *slot = value;
		BakerMaterial *m = &g_array_index (out, BakerMaterial, GPOINTER_TO_UINT (key));

		if (slot->material != NULL)
			_lrg_baker_material_set_from_material (m, slot->material);
		if (slot->texture != NULL)
		{
			g_clear_pointer (&m->albedo, _lrg_baker_texture_unref);
			g_clear_pointer (&m->no_albedo, g_free);
			m->albedo = _lrg_baker_texture_ref (slot->texture);
		}
		m->priority = slot->priority;
	}
	for (i = 0; i < out->len; i++)
	{
		warn_about (self, g_array_index (out, BakerMaterial, i).no_albedo);
		warn_about (self, g_array_index (out, BakerMaterial, i).no_glow);
	}
	return out;
}

static gboolean
plan_takes (LrgSpriteBaker  *self,
            Bake            *bake,
            GError         **error)
{
	const BakerOptions *o = &self->options;
	guint64             total = 0;
	guint               i;

	bake->takes = g_array_new (FALSE, TRUE, sizeof (Take));
	if (self->clips->len == 0)
	{
		Take take;

		memset (&take, 0, sizeof take);
		take.name = "pose";
		take.n_frames = 1;
		take.frame_time = 1.0f / DEFAULT_FPS;
		take.loop = TRUE;
		g_array_append_val (bake->takes, take);
	}
	for (i = 0; i < self->clips->len; i++)
	{
		const Clip *clip = g_ptr_array_index (self->clips, i);
		Take        take;

		memset (&take, 0, sizeof take);
		take.clip = clip;
		take.name = clip->name;
		take.loop = clip->loop;
		take.n_frames = clip->n_frames;
		if (clip->clip != NULL)
		{
			take.duration = _lrg_baker_source_has_skeleton (self->source)
			                ? lrg_animation_clip_get_duration (clip->clip) : -1.0;
			/* there and back */
			if (lrg_animation_clip_get_loop_mode (clip->clip) == LRG_ANIMATION_LOOP_PINGPONG)
				take.duration *= 2.0;
		}
		else if (_lrg_baker_source_has_func (self->source))
		{
			take.n_frames = MAX (take.n_frames, 1);
			take.duration = take.n_frames / (gdouble) (clip->fps > 0.0f ? clip->fps : DEFAULT_FPS);
		}
		else
			take.duration = _lrg_baker_source_get_duration (self->source, clip->source);
		if (!(take.duration >= 0.0) || !isfinite (take.duration))
		{
			g_set_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_CLIP,
			             clip->clip != NULL ? "The clip '%s' needs a source with a skeleton"
			                                : "The source has no clip '%s'",
			             clip->clip != NULL ? clip->name : clip->source);
			return FALSE;
		}
		if (take.n_frames == 0)
			take.n_frames = (guint) CLAMP (rint (take.duration * (clip->fps > 0.0f ? clip->fps : DEFAULT_FPS)), 1.0,
			                               (gdouble) MAX_CLIP_FRAMES);
		if (clip->fps > 0.0f)
			take.frame_time = 1.0f / clip->fps;
		else if (clip->n_frames > 0 && take.duration > 0.0)
			take.frame_time = (gfloat) (take.duration / take.n_frames);
		else
			take.frame_time = 1.0f / DEFAULT_FPS;
		g_array_append_val (bake->takes, take);
	}
	for (i = 0; i < bake->takes->len; i++)
	{
		Take *take = &g_array_index (bake->takes, Take, i);

		/* before anything is posed: that can take long */
		total += (guint64) take->n_frames * self->n_directions;
		if (total * MAX (o->frame_width, 1) * MAX (o->frame_height, 1) > MAX_SHEET_PIXELS)
		{
			g_set_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_SIZE,
			             "%" G_GUINT64_FORMAT " or more frames are too many for one sheet", total);
			return FALSE;
		}
		take->first = bake->n_images;
		bake->max_frames = MAX (bake->max_frames, take->n_frames);
		bake->n_images += take->n_frames * self->n_directions;
	}
	return TRUE;
}

/* the part of a clip a frame shows, 0 .. 1 */
static gdouble
frame_phase (const Take *take,
             guint       frame)
{
	if (take->loop)
		return (gdouble) frame / take->n_frames;
	return take->n_frames > 1 ? (gdouble) frame / (take->n_frames - 1) : 0.0;
}

static void
pose_at (Bake       *bake,
         const Take *take,
         gdouble     phase,
         BakerGeo   *geo)
{
	BakerMoment moment;
	gfloat     *pos;
	guint       i;

	memset (&moment, 0, sizeof moment);
	if (take->clip != NULL)
	{
		moment.name = take->clip->source;
		moment.clip = take->clip->clip;
		/* the end of a repeating clip is the start again for whoever wraps */
		moment.time = take->duration * MIN (phase, take->clip->clip != NULL && take->loop ? 0.9999 : 1.0);
	}
	_lrg_baker_source_pose (bake->baker->source, &moment, geo);
	if (take->travel[0] == 0.0f && take->travel[2] == 0.0f)
		return;
	pos = (gfloat *) (gpointer) geo->pos->data;
	for (i = 0; i + 2 < geo->pos->len; i += 3)
	{
		pos[i] -= take->travel[0] * (gfloat) phase;
		pos[i + 2] -= take->travel[2] * (gfloat) phase;
	}
}

static gint
compare_floats (const void *a,
                const void *b)
{
	gfloat x = *(const gfloat *) a;
	gfloat y = *(const gfloat *) b;

	return x < y ? -1 : x > y;
}

/* what body_motion() needs of a pose */
static void
remember_pose (BakerGeo       *to,
               const BakerGeo *from)
{
	_lrg_baker_geo_clear (to);
	g_array_append_vals (to->pos, from->pos->data, from->pos->len);
	g_array_append_vals (to->idx, from->idx->data, from->idx->len);
	to->remade = from->remade;
}

/*
 * How far the body moved from one pose to another: per axis the median over
 * the vertices, which limbs that swing do not disturb.  FALSE when the two
 * are not the same vertices.
 */
static gboolean
body_motion (const BakerGeo *from,
             const BakerGeo *to,
             gfloat         *out)
{
	const gfloat       *a = (const gfloat *) (gconstpointer) from->pos->data;
	const gfloat       *b = (const gfloat *) (gconstpointer) to->pos->data;
	guint               n = from->pos->len / 3;
	guint               stride = MAX (n / 4096, 1);
	g_autofree gfloat  *values = NULL;
	gint                axis;

	out[0] = out[1] = out[2] = 0.0f;
	/* as many vertices are not yet the same ones */
	if (from->remade || to->remade || from->pos->len != to->pos->len || n == 0 || from->idx->len != to->idx->len
	    || (from->idx->len > 0 && memcmp (from->idx->data, to->idx->data, from->idx->len * sizeof (guint32)) != 0))
		return FALSE;
	values = g_new (gfloat, n / stride + 1);
	for (axis = 0; axis < 3; axis++)
	{
		guint count = 0;
		guint i;

		for (i = 0; i < n; i += stride)
		{
			gfloat d = b[(gsize) i * 3 + (gsize) axis] - a[(gsize) i * 3 + (gsize) axis];

			if (isfinite (d))
				values[count++] = d;
		}
		if (count == 0)
			return FALSE;
		qsort (values, count, sizeof (gfloat), compare_floats);
		out[axis] = values[count / 2];
	}
	return TRUE;
}

static gboolean
geo_bounds (const BakerGeo *geo,
            gfloat         *low,
            gfloat         *high)
{
	const gfloat  *pos = (const gfloat *) (gconstpointer) geo->pos->data;
	const guint32 *idx = (const guint32 *) (gconstpointer) geo->idx->data;
	gboolean       any = FALSE;
	guint          i;
	gint           c;

	for (c = 0; c < 3; c++)
	{
		low[c] = G_MAXFLOAT;
		high[c] = -G_MAXFLOAT;
	}
	for (i = 0; i < geo->idx->len; i++)
	{
		const gfloat *p = pos + (gsize) idx[i] * 3;

		if (!isfinite (p[0]) || !isfinite (p[1]) || !isfinite (p[2]))
			continue;
		any = TRUE;
		for (c = 0; c < 3; c++)
		{
			low[c] = MIN (low[c], p[c]);
			high[c] = MAX (high[c], p[c]);
		}
	}
	return any;
}

/* where the feet are, from the first pose */
static void
find_pivot (LrgSpriteBaker *self,
            const gfloat   *low,
            const gfloat   *high,
            gfloat         *pivot)
{
	gboolean origin = TRUE;
	gint     c;

	if (self->has_pivot)
	{
		memcpy (pivot, self->pivot, 3 * sizeof (gfloat));
		return;
	}
	/* the origin: in the middle half across, near the lowest point */
	for (c = 0; c < 3; c += 2)
	{
		gfloat size = high[c] - low[c];

		if (0.0f < low[c] + size * 0.25f || 0.0f > high[c] - size * 0.25f)
			origin = FALSE;
	}
	if (fabsf (low[1]) > (high[1] - low[1]) * 0.05f)
		origin = FALSE;
	pivot[0] = origin ? 0.0f : (low[0] + high[0]) * 0.5f;
	pivot[1] = origin ? 0.0f : low[1];
	pivot[2] = origin ? 0.0f : (low[2] + high[2]) * 0.5f;
}

static void
orient_direction (const Bake  *bake,
                  guint        direction,
                  BakerCamera *camera)
{
	*camera = bake->base;
	_lrg_baker_camera_orient (camera, bake->baker->options.pitch,
	                          lrg_sprite_baker_get_direction_angle (bake->baker, direction)
	                          - bake->baker->options.front);
}

static gfloat
dot (const gfloat *a,
     const gfloat *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void
report (LrgSpriteBaker *self,
        gdouble         fraction)
{
	g_signal_emit (self, signals[SIGNAL_PROGRESS], 0, fraction);
}

/*
 * The one scale, frame size and pivot pixel for everything: poses every
 * frame once and measures it from every direction.
 */
static gboolean
plan_framing (LrgSpriteBaker  *self,
              Bake            *bake,
              GCancellable    *cancellable,
              GError         **error)
{
	const BakerOptions  *o = &self->options;
	g_autoptr(BakerGeo)  first = _lrg_baker_geo_new ();
	g_autoptr(BakerGeo)  geo = _lrg_baker_geo_new ();
	gfloat               reach = 0.0f;       /* across, from the pivot */
	gfloat               above = -G_MAXFLOAT;
	gfloat               below = G_MAXFLOAT;
	gfloat               slack = (o->pixel_lock ? 0.5f : 0.0f) + (o->snap_details ? 0.5f : 0.0f);
	gfloat               border;
	gfloat               scale = o->pixels_per_unit;
	gboolean             measured = FALSE;
	gint                 need_w;
	gint                 need_h;
	guint                done = 0;
	guint                t;
	guint                f;
	guint                d;
	guint                i;

	bake->base.options = o;
	bake->base.materials = bake->materials;
	for (t = 0; t < bake->takes->len; t++)
	{
		Take *take = &g_array_index (bake->takes, Take, t);

		pose_at (bake, take, 0.0, geo);
		if (!measured)
		{
			gfloat low[3];
			gfloat high[3];

			if (geo_bounds (geo, low, high))
			{
				measured = TRUE;
				find_pivot (self, low, high, bake->base.pivot);
				bake->base.extent = MAX (MAX (high[0] - low[0], high[1] - low[1]), high[2] - low[2]);
			}
		}

		/* steady travel of a clip that repeats */
		if (take->loop && o->in_place && take->n_frames > 1 && take->clip != NULL)
		{
			gfloat travel[3];

			remember_pose (first, geo);
			pose_at (bake, take, 1.0, geo);
			if (body_motion (first, geo, travel)
			    && hypotf (travel[0], travel[2]) > TRAVEL_MIN * bake->base.extent)
			{
				take->travel[0] = travel[0];
				take->travel[2] = travel[2];
			}
		}

		for (f = 0; f < take->n_frames; f++)
		{
			const gfloat *pos;

			pose_at (bake, take, frame_phase (take, f), geo);
			pos = (const gfloat *) (gconstpointer) geo->pos->data;
			for (d = 0; d < self->n_directions; d++)
			{
				BakerCamera camera;

				if (g_cancellable_set_error_if_cancelled (cancellable, error))
					return FALSE;
				orient_direction (bake, d, &camera);
				for (i = 0; i < geo->idx->len; i++)
				{
					const gfloat *q = pos + (gsize) g_array_index (geo->idx, guint32, i) * 3;
					gfloat        p[3];
					gfloat        x;
					gfloat        y;

					p[0] = q[0] - bake->base.pivot[0];
					p[1] = q[1] - bake->base.pivot[1];
					p[2] = q[2] - bake->base.pivot[2];
					x = fabsf (dot (p, camera.right));
					y = dot (p, camera.up);
					if (!isfinite (x) || !isfinite (y))
						continue;
					reach = MAX (reach, x);
					above = MAX (above, y);
					below = MIN (below, y);
				}
			}
			done += self->n_directions;
			report (self, FRAMED * done / bake->n_images);
		}
	}
	if (!measured || above < below)
	{
		g_set_error_literal (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_EMPTY,
		                     "The source has no triangles");
		return FALSE;
	}

	above = MAX (above, 0.0f);
	below = MIN (below, 0.0f);
	if (!isfinite (bake->base.extent) || !isfinite (above - below))
	{
		g_set_error_literal (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_SIZE,
		                     "The model is too large to measure");
		return FALSE;
	}
	bake->base.extent = MAX (bake->base.extent, 1e-6f);
	border = (gfloat) o->margin + (o->outline != LRG_PIXEL_OUTLINE_NONE && !_lrg_baker_outline_is_inner (o) ? 1.0f : 0.0f);
	if (scale <= 0.0f)
	{
		gfloat fit_x = (gfloat) (o->frame_width / 2) - border - slack;
		/* the pivot is on a whole row, which can cost one */
		gfloat fit_y = below < 0.0f ? (gfloat) o->frame_height - 2.0f * (border + slack) - 1.0f
		                            : (gfloat) o->frame_height - (border + slack) - ceilf (border + slack);

		if (o->frame_width == 0 && o->frame_height == 0)
		{
			g_set_error_literal (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_SIZE,
			                     "Either a frame size or pixels per unit is needed");
			return FALSE;
		}
		if ((o->frame_width > 0 && fit_x < 1.0f) || (o->frame_height > 0 && fit_y < 1.0f))
		{
			g_set_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_SIZE,
			             "A frame of %ux%u has no room inside its margin", o->frame_width, o->frame_height);
			return FALSE;
		}
		scale = G_MAXFLOAT;
		if (o->frame_width > 0)
			scale = MIN (scale, fit_x / MAX (reach, bake->base.extent * 1e-3f));
		if (o->frame_height > 0)
			scale = MIN (scale, fit_y / MAX (above - below, bake->base.extent * 1e-3f));
	}
	if (reach * scale > 1e6f || (above - below) * scale > 1e6f)
	{
		g_set_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_SIZE,
		             "The model needs frames of %.0fx%.0f at %g pixels per unit", 2.0 * (gdouble) reach * scale,
		             (gdouble) (above - below) * scale, (gdouble) scale);
		return FALSE;
	}
	need_w = 2 * (gint) ceilf (reach * scale + border + slack - 1e-3f);
	bake->base.pivot_y = (gint) ceilf (above * scale + border + slack - 1e-3f);
	need_h = bake->base.pivot_y + (gint) ceilf (-below * scale + border + slack - 1e-3f);
	bake->base.scale = scale;
	bake->base.width = o->frame_width > 0 ? (gint) o->frame_width : need_w;
	bake->base.height = o->frame_height > 0 ? (gint) o->frame_height : need_h;
	/* an odd width has its spare column on the right of the pivot */
	if (need_w > bake->base.width - (bake->base.width & 1) || need_h > bake->base.height
	    || bake->base.width > LRG_SPRITE_BAKER_MAX_FRAME_SIZE || bake->base.height > LRG_SPRITE_BAKER_MAX_FRAME_SIZE)
	{
		g_set_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_SIZE,
		             "The model needs frames of %dx%d at %g pixels per unit", need_w, need_h, (gdouble) scale);
		return FALSE;
	}
	bake->base.pivot_x = bake->base.width / 2;
	/* the feet go to the bottom, spare rows above the head */
	bake->base.pivot_y += bake->base.height - need_h;
	return TRUE;
}

/* ==========================================================================
 * Rendering
 * ========================================================================== */

typedef struct
{
	const BakerCamera *camera;
	const BakerGeo    *geo;
	LrgBakeBvh        *shadow;
	BakerPx           *out;
} Job;

static void
run_job (gpointer data,
         gpointer user_data)
{
	Job *job = data;

	_lrg_baker_render (job->camera, job->geo, job->shadow, job->out);
	g_free (job);
}

static gsize
image_size (const Bake *bake)
{
	return (gsize) bake->base.width * (gsize) bake->base.height;
}

static gboolean
no_memory (const Bake  *bake,
           GError     **error)
{
	g_set_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_SIZE, "No memory for %u frames of %dx%d",
	             bake->n_images, bake->base.width, bake->base.height);
	return FALSE;
}

static gboolean
render_images (LrgSpriteBaker  *self,
               Bake            *bake,
               GCancellable    *cancellable,
               GError         **error)
{
	const BakerOptions *o = &self->options;
	guint               n_threads = o->threads > 0 ? o->threads : g_get_num_processors ();
	guint               batch = CLAMP (n_threads * 2 / self->n_directions, 1, 16);
	gsize               per_job = image_size (bake) * o->supersample * o->supersample * BAKER_SAMPLE_BYTES;
	g_autoptr(BakerGeo) first = _lrg_baker_geo_new ();
	GPtrArray          *geos = g_ptr_array_new_with_free_func ((GDestroyNotify) _lrg_baker_geo_free);
	gboolean            ok = TRUE;
	guint               done = 0;
	guint               t;
	guint               f;
	guint               d;

	bake->cameras = g_try_new0 (BakerCamera, bake->n_images);
	bake->pixels = g_try_new0 (BakerPx, image_size (bake) * bake->n_images);
	if (bake->cameras == NULL || bake->pixels == NULL)
	{
		g_ptr_array_unref (geos);
		return no_memory (bake, error);
	}
	n_threads = MIN (n_threads, (guint) MAX (MAX_SAMPLE_BYTES / per_job, 1));
	while (geos->len < batch)
		g_ptr_array_add (geos, _lrg_baker_geo_new ());

	for (t = 0; ok && t < bake->takes->len; t++)
	{
		const Take *take = &g_array_index (bake->takes, Take, t);

		for (f = 0; ok && f < take->n_frames; f += batch)
		{
			g_autoptr(GPtrArray) shadows = g_ptr_array_new_with_free_func (g_object_unref);
			GThreadPool         *pool = NULL;
			guint                n = MIN (batch, take->n_frames - f);
			guint                b;

			if (g_cancellable_set_error_if_cancelled (cancellable, error))
			{
				ok = FALSE;
				break;
			}
			if (n_threads > 1)
				pool = g_thread_pool_new (run_job, NULL, (gint) n_threads, FALSE, NULL);
			for (b = 0; b < n; b++)
			{
				BakerGeo   *geo = g_ptr_array_index (geos, b);
				LrgBakeBvh *shadow = NULL;
				gfloat      motion[3];
				gboolean    moved;

				pose_at (bake, take, frame_phase (take, f + b), geo);
				if (f + b == 0)
					remember_pose (first, geo);
				moved = o->pixel_lock && body_motion (first, geo, motion);
				if (o->shadows && geo->idx->len > 0)
				{
					shadow = lrg_bake_bvh_new ();
					if (!lrg_bake_bvh_build (shadow, (const gfloat *) (gpointer) geo->pos->data, geo->pos->len,
					                         (const guint32 *) (gpointer) geo->idx->data, geo->idx->len))
						g_clear_object (&shadow);
					else
						g_ptr_array_add (shadows, shadow);
				}
				for (d = 0; d < self->n_directions; d++)
				{
					guint        image = take->first + d * take->n_frames + f + b;
					BakerCamera *camera = &bake->cameras[image];
					Job         *job = g_new0 (Job, 1);

					orient_direction (bake, d, camera);
					if (moved)
					{
						gfloat x = dot (motion, camera->right) * camera->scale;
						gfloat y = dot (motion, camera->up) * camera->scale;

						camera->lock_x = (gint) floorf (x + 0.5f);
						camera->lock_y = -(gint) floorf (y + 0.5f);
						camera->shift_x = (gfloat) camera->lock_x - x;
						camera->shift_y = (gfloat) -camera->lock_y - y;
					}
					job->camera = camera;
					job->geo = geo;
					job->shadow = shadow;
					job->out = bake->pixels + image_size (bake) * image;
					if (pool != NULL)
						g_thread_pool_push (pool, job, NULL);
					else
						run_job (job, NULL);
				}
			}
			if (pool != NULL)
				g_thread_pool_free (pool, FALSE, TRUE);
			done += n * self->n_directions;
			report (self, FRAMED + (DRAWN - FRAMED) * done / bake->n_images);
		}
	}
	g_ptr_array_unref (geos);
	return ok;
}

/* Each frame is written over where it is; the frames after it still need what
 * it was, and the last one of a loop needs the first. */
static gboolean
stabilize_images (LrgSpriteBaker  *self,
                  Bake            *bake,
                  GCancellable    *cancellable,
                  GError         **error)
{
	gsize               size = image_size (bake);
	g_autofree BakerPx *start = g_try_new (BakerPx, size);
	g_autofree BakerPx *before = g_try_new (BakerPx, size);
	g_autofree BakerPx *now = g_try_new (BakerPx, size);
	guint               t;
	guint               d;
	guint               f;

	if (start == NULL || before == NULL || now == NULL)
		return no_memory (bake, error);
	for (t = 0; t < bake->takes->len; t++)
	{
		const Take *take = &g_array_index (bake->takes, Take, t);

		if (take->n_frames < 4)
			continue;
		for (d = 0; d < self->n_directions; d++)
		{
			guint              n = take->n_frames;
			const BakerCamera *cameras = &bake->cameras[take->first + d * n];
			BakerPx           *px = bake->pixels + size * (take->first + d * n);

			memcpy (start, px, size * sizeof (BakerPx));
			memcpy (before, px + size * (n - 1), size * sizeof (BakerPx));
			for (f = 0; f < n; f++)
			{
				BakerPx *swap;
				guint    after = (f + 1) % n;

				if (g_cancellable_set_error_if_cancelled (cancellable, error))
					return FALSE;
				memcpy (now, px + size * f, size * sizeof (BakerPx));
				if (take->loop || (f > 0 && f + 1 < n))
					_lrg_baker_stabilize (&cameras[f], before, &cameras[(f + n - 1) % n],
					                      after == 0 ? start : px + size * after, &cameras[after], now, px + size * f);
				swap = before;
				before = now;
				now = swap;
			}
		}
	}
	return TRUE;
}

/* ==========================================================================
 * The sheet
 * ========================================================================== */

static guint
choose_columns (LrgSpriteBaker *self,
                const Bake     *bake)
{
	guint i;

	if (self->options.columns > 0)
		return self->options.columns;
	for (i = 1; i < bake->takes->len; i++)
		if (g_array_index (bake->takes, Take, i).n_frames != g_array_index (bake->takes, Take, 0).n_frames)
			return 0;
	/* one frame per animation: a row per clip */
	if (bake->max_frames == 1)
		return self->n_directions;
	/* long animations or many of them: closer to a square */
	if (bake->max_frames * ((guint) bake->base.width + self->options.padding) > MAX_ROW_LAYOUT
	    || bake->n_images / bake->max_frames * ((guint) bake->base.height + self->options.padding) > MAX_ROW_LAYOUT)
		return 0;
	return bake->max_frames;
}

static GrlImage *
build_extra (LrgSpriteBaker *self,
             const Bake     *bake,
             const gchar    *name,
             gboolean        normals,
             GError        **error)
{
	g_autoptr(LrgSpriteSheetBuilder)  builder = lrg_sprite_sheet_builder_new ();
	g_autoptr(LrgSpriteSheet)         sheet = NULL;
	gsize                             size = image_size (bake);
	g_autofree guint8                *rgba = g_new (guint8, size * 4);
	guint                             i;
	gsize                             k;
	gint                              c;

	for (i = 0; i < bake->n_images; i++)
	{
		const BakerPx *px = bake->pixels + size * i;

		memset (rgba, 0, size * 4);
		for (k = 0; k < size; k++)
		{
			if (normals)
			{
				if (!(px[k].flags & (BAKER_PX_FILLED | BAKER_PX_OUTLINE)))
					continue;
				for (c = 0; c < 3; c++)
					rgba[k * 4 + (gsize) c] = (guint8) (CLAMP (px[k].normal[c] * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f + 0.5f);
				rgba[k * 4 + 3] = 255;
			}
			else if ((px[k].flags & (BAKER_PX_FILLED | BAKER_PX_OUTLINE)) == BAKER_PX_FILLED
			         && px[k].glow[0] + px[k].glow[1] + px[k].glow[2] > 0.004f)
			{
				gfloat most = MAX (1.0f, MAX (px[k].glow[0], MAX (px[k].glow[1], px[k].glow[2])));

				for (c = 0; c < 3; c++)
					rgba[k * 4 + (gsize) c] = (guint8) (_lrg_baker_encode (px[k].glow[c] / most) * 255.0f + 0.5f);
				rgba[k * 4 + 3] = 255;
			}
		}
		lrg_sprite_sheet_builder_add_frame_pixels (builder, rgba, bake->base.width, bake->base.height,
		                                           bake->base.width * 4);
	}
	lrg_sprite_sheet_builder_set_layout (builder, choose_columns (self, bake), self->options.padding);
	sheet = lrg_sprite_sheet_builder_build (builder, name, error);
	return sheet != NULL ? g_object_ref (lrg_sprite_sheet_builder_get_image (builder)) : NULL;
}

static gchar *
animation_name (LrgSpriteBaker *self,
                const gchar    *clip,
                guint           direction)
{
	g_autofree gchar *suffix = NULL;

	if (self->n_directions == 1)
		return g_strdup (clip);
	suffix = lrg_sprite_baker_get_direction_name (self, direction);
	return g_strdup_printf ("%s-%s", clip, suffix);
}

static LrgSpriteSheet *
build_sheet (LrgSpriteBaker  *self,
             const Bake      *bake,
             const BakerRgba *colors,
             const gchar     *name,
             GError         **error)
{
	g_autoptr(LrgSpriteSheetBuilder)  builder = lrg_sprite_sheet_builder_new ();
	LrgSpriteSheet                   *sheet;
	gsize                             size = image_size (bake);
	guint                             i;
	guint                             t;
	guint                             d;

	for (i = 0; i < bake->n_images; i++)
		lrg_sprite_sheet_builder_add_frame_pixels (builder, (const guint8 *) (colors + size * i), bake->base.width,
		                                           bake->base.height, bake->base.width * 4);
	for (t = 0; t < bake->takes->len; t++)
	{
		const Take *take = &g_array_index (bake->takes, Take, t);

		for (d = 0; d < self->n_directions; d++)
		{
			g_autofree gchar *animation = animation_name (self, take->name, d);

			if (!lrg_sprite_sheet_builder_add_animation_range (builder, animation, take->first + d * take->n_frames,
			                                                   take->n_frames, take->frame_time, take->loop))
			{
				g_set_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_CLIP,
				             "Two animations are called '%s'", animation);
				return NULL;
			}
		}
	}
	lrg_sprite_sheet_builder_set_layout (builder, choose_columns (self, bake), self->options.padding);
	sheet = lrg_sprite_sheet_builder_build (builder, name, error);
	if (sheet == NULL)
		return NULL;
	self->image = g_object_ref (lrg_sprite_sheet_builder_get_image (builder));

	/* what the builder does not know: the pivot, and clips for .rsprite */
	for (i = 0; i < lrg_sprite_sheet_get_frame_count (sheet); i++)
		lrg_atlas_region_set_pivot (lrg_sprite_sheet_get_frame (sheet, i), (gfloat) bake->base.pivot_x,
		                            (gfloat) bake->base.pivot_y);
	for (t = 0; t < bake->takes->len; t++)
	{
		const Take *take = &g_array_index (bake->takes, Take, t);

		for (d = 0; d < self->n_directions; d++)
		{
			g_autofree gchar              *animation = animation_name (self, take->name, d);
			g_autoptr(LrgSpriteAnimation)  clip = lrg_sprite_animation_new (animation);

			lrg_sprite_animation_set_fps (clip, 1.0f / take->frame_time);
			lrg_sprite_animation_set_loop_mode (clip, take->loop ? LRG_SPRITE_LOOP_LOOP : LRG_SPRITE_LOOP_ONCE);
			for (i = 0; i < take->n_frames; i++)
				lrg_sprite_animation_add_frame (clip, take->first + d * take->n_frames + i, 0.0f);
			lrg_sprite_sheet_add_clip (sheet, clip);
		}
	}
	return sheet;
}

static LrgSpriteSheet *
bake_sheet (LrgSpriteBaker  *self,
            const gchar     *name,
            GCancellable    *cancellable,
            GError         **error)
{
	const BakerOptions        *o;
	g_auto(Bake)               bake = { NULL };
	g_autofree BakerRgba      *colors = NULL;
	g_autoptr(LrgSpriteSheet)  sheet = NULL;
	gsize                      size;
	gsize                      n_pixels;
	guint                      i;

	o = &self->options;
	forget_results (self);
	if (self->source == NULL)
	{
		g_set_error_literal (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_EMPTY,
		                     "There is no model to bake");
		return NULL;
	}
	bake.baker = self;
	bake.materials = make_materials (self);
	if (!plan_takes (self, &bake, error) || !plan_framing (self, &bake, cancellable, error))
		return NULL;
	size = image_size (&bake);
	if (((gsize) bake.base.width + o->padding) * ((gsize) bake.base.height + o->padding) * bake.n_images
	    > MAX_SHEET_PIXELS)
	{
		g_set_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_SIZE,
		             "%u frames of %dx%d are too many for one sheet", bake.n_images, bake.base.width,
		             bake.base.height);
		return NULL;
	}
	if (!render_images (self, &bake, cancellable, error))
		return NULL;
	if (o->stabilize && o->bands > 1 && !stabilize_images (self, &bake, cancellable, error))
		return NULL;

	n_pixels = size * bake.n_images;
	colors = g_try_new0 (BakerRgba, n_pixels);
	if (colors == NULL)
	{
		no_memory (&bake, error);
		return NULL;
	}
	for (i = 0; i < bake.n_images; i++)
	{
		if (g_cancellable_set_error_if_cancelled (cancellable, error))
			return NULL;
		_lrg_baker_finish (&bake.cameras[i], bake.pixels + size * i, colors + size * i);
	}
	report (self, 0.5 * (DRAWN + 1.0));

	/* one palette for all of them */
	if (self->palette != NULL)
		self->used_palette = g_bytes_ref (self->palette);
	else if (o->palette_size > 0)
	{
		GByteArray *found;
		guint8      line[3];

		line[0] = o->outline_color.r;
		line[1] = o->outline_color.g;
		line[2] = o->outline_color.b;
		found = _lrg_baker_extract_palette (colors, n_pixels, o->palette_size, line,
		                                    o->outline != LRG_PIXEL_OUTLINE_NONE && _lrg_baker_outline_tint (o) <= 0.0f
		                                    ? 1 : 0, cancellable);
		if (found == NULL)
		{
			g_cancellable_set_error_if_cancelled (cancellable, error);
			return NULL;
		}
		self->used_palette = g_byte_array_free_to_bytes (found);
	}
	if (self->used_palette != NULL)
	{
		gsize         n_bytes = 0;
		const guint8 *rgb = g_bytes_get_data (self->used_palette, &n_bytes);

		if (n_bytes > 0)
			_lrg_baker_apply_palette (colors, n_pixels, rgb, (guint) (n_bytes / 3));
	}
	if (o->cleanup && o->dither <= 0.0f)
		for (i = 0; i < bake.n_images; i++)
			_lrg_baker_clean_colors (&bake.cameras[i], bake.pixels + size * i, colors + size * i);

	if (g_cancellable_set_error_if_cancelled (cancellable, error))
		return NULL;
	sheet = build_sheet (self, &bake, colors, name, error);
	if (sheet != NULL && o->normal_map)
	{
		self->normal_image = build_extra (self, &bake, name, TRUE, error);
		if (self->normal_image == NULL)
			g_clear_object (&sheet);
	}
	if (sheet != NULL && o->emissive_map)
	{
		self->emissive_image = build_extra (self, &bake, name, FALSE, error);
		if (self->emissive_image == NULL)
			g_clear_object (&sheet);
	}
	if (sheet == NULL)
	{
		forget_results (self);
		return NULL;
	}
	self->width = bake.base.width;
	self->height = bake.base.height;
	self->pivot_x = bake.base.pivot_x;
	self->pivot_y = bake.base.pivot_y;
	self->scale = bake.base.scale;
	report (self, 1.0);
	return g_steal_pointer (&sheet);
}

LrgSpriteSheet *
lrg_sprite_baker_bake (LrgSpriteBaker  *self,
                       const gchar     *name,
                       GCancellable    *cancellable,
                       GError         **error)
{
	LrgSpriteSheet *sheet;

	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), NULL);
	g_return_val_if_fail (name != NULL, NULL);
	g_return_val_if_fail (cancellable == NULL || G_IS_CANCELLABLE (cancellable), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	g_return_val_if_fail (!self->baking, NULL);

	/* handlers of "progress" and pose functions run in here */
	g_object_ref (self);
	self->baking = TRUE;
	sheet = bake_sheet (self, name, cancellable, error);
	self->baking = FALSE;
	g_object_unref (self);
	return sheet;
}

/* ==========================================================================
 * Results
 * ========================================================================== */

gchar *
lrg_sprite_baker_get_animation_name (LrgSpriteBaker *self,
                                     guint           clip,
                                     guint           direction)
{
	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), NULL);
	g_return_val_if_fail (direction < self->n_directions, NULL);

	if (clip >= MAX (self->clips->len, 1))
		return NULL;
	return animation_name (self, self->clips->len == 0 ? "pose"
	                             : ((const Clip *) g_ptr_array_index (self->clips, clip))->name, direction);
}

GrlImage *
lrg_sprite_baker_get_image (LrgSpriteBaker *self)
{
	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), NULL);

	return self->image;
}

GrlImage *
lrg_sprite_baker_get_normal_image (LrgSpriteBaker *self)
{
	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), NULL);

	return self->normal_image;
}

GrlImage *
lrg_sprite_baker_get_emissive_image (LrgSpriteBaker *self)
{
	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), NULL);

	return self->emissive_image;
}

LrgPalette *
lrg_sprite_baker_get_palette (LrgSpriteBaker *self)
{
	LrgPalette   *palette;
	const guint8 *rgb;
	gsize         size = 0;
	gsize         i;

	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), NULL);

	if (self->used_palette == NULL)
		return NULL;
	palette = lrg_palette_new (NULL);
	rgb = g_bytes_get_data (self->used_palette, &size);
	for (i = 0; i + 2 < size; i += 3)
	{
		GrlColor color;

		color.r = rgb[i];
		color.g = rgb[i + 1];
		color.b = rgb[i + 2];
		color.a = 255;
		lrg_palette_add_color (palette, &color, NULL);
	}
	return palette;
}

gfloat
lrg_sprite_baker_get_layout (LrgSpriteBaker *self,
                             gint           *width,
                             gint           *height,
                             gint           *pivot_x,
                             gint           *pivot_y)
{
	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), 0.0f);

	if (width != NULL)
		*width = self->width;
	if (height != NULL)
		*height = self->height;
	if (pivot_x != NULL)
		*pivot_x = self->pivot_x;
	if (pivot_y != NULL)
		*pivot_y = self->pivot_y;
	return self->scale;
}

/* the pictures of the model and of the materials given for its slots */
static gboolean
uses_file (const gchar *path,
           gpointer     user_data)
{
	LrgSpriteBaker   *self = user_data;
	g_autofree gchar *full = g_canonicalize_filename (path, NULL);
	GHashTableIter    iter;
	gpointer          value;

	if (self->source != NULL && _lrg_baker_source_uses_file (self->source, full))
		return TRUE;
	g_hash_table_iter_init (&iter, self->slots);
	while (g_hash_table_iter_next (&iter, NULL, &value))
		if (((const Slot *) value)->material != NULL
		    && _lrg_baker_material_uses_file (((const Slot *) value)->material, full))
			return TRUE;
	return FALSE;
}

/* Whether an image of a bake may be written to @path.  Only a name the caller
 * gave (@asked) may replace a file that is not ours. */
static gboolean
check_image_path (LrgSpriteBaker  *self,
                  const gchar     *path,
                  gboolean         asked,
                  GError         **error)
{
	if (!g_file_test (path, G_FILE_TEST_EXISTS))
		return TRUE;
	if (uses_file (path, self))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_EXISTS, "The model uses the picture '%s': choose another name", path);
		return FALSE;
	}
	if (!asked && !_lrg_sheet_is_generated (path))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_EXISTS,
		             "'%s' exists and was not made by a bake: choose another name", path);
		return FALSE;
	}
	return TRUE;
}

gboolean
lrg_sprite_baker_save (LrgSpriteBaker  *self,
                       LrgSpriteSheet  *sheet,
                       const gchar     *png_path,
                       const gchar     *sheet_path,
                       GError         **error)
{
	const gchar      *endings[4] = { ".png", NULL, NULL, NULL };
	g_autofree gchar *stem = NULL;
	g_autofree gchar *image = NULL;
	g_autofree gchar *normal = NULL;
	g_autofree gchar *emissive = NULL;
	g_autofree gchar *sheet_dir = NULL;
	g_autofree gchar *texture = NULL;
	guint             n = 1;

	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), FALSE);
	g_return_val_if_fail (LRG_IS_SPRITE_SHEET (sheet), FALSE);
	g_return_val_if_fail (png_path != NULL || sheet_path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	forget_paths (self);
	if (self->image == NULL)
	{
		g_set_error_literal (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_EMPTY,
		                     "There is no bake to save");
		return FALSE;
	}
	if (self->normal_image != NULL)
		endings[n++] = "-normal.png";
	if (self->emissive_image != NULL)
		endings[n++] = "-emissive.png";

	/* every name is settled before anything is written */
	if (png_path != NULL)
	{
		stem = g_strndup (png_path, strlen (png_path) - (g_str_has_suffix (png_path, ".png") ? 4 : 0));
		image = g_strdup (png_path);
	}
	else
	{
		stem = _lrg_sheet_pick_stem (sheet_path, endings, uses_file, self);
		image = g_strconcat (stem, ".png", NULL);
	}
	normal = self->normal_image != NULL ? g_strconcat (stem, "-normal.png", NULL) : NULL;
	emissive = self->emissive_image != NULL ? g_strconcat (stem, "-emissive.png", NULL) : NULL;
	if (!check_image_path (self, image, TRUE, error)
	    || (normal != NULL && !check_image_path (self, normal, FALSE, error))
	    || (emissive != NULL && !check_image_path (self, emissive, FALSE, error)))
		return FALSE;

	if (!_lrg_sheet_write_image (self->image, image, error)
	    || (normal != NULL && !_lrg_sheet_write_image (self->normal_image, normal, error))
	    || (emissive != NULL && !_lrg_sheet_write_image (self->emissive_image, emissive, error)))
		return FALSE;
	if (sheet_path == NULL)
		lrg_sprite_sheet_set_texture_path (sheet, image);
	else
	{
		sheet_dir = g_path_get_dirname (sheet_path);
		texture = _lrg_sheet_relative_path (image, sheet_dir);
		lrg_sprite_sheet_set_texture_path (sheet, texture);
		if (!(g_str_has_suffix (sheet_path, ".rsprite")
		      ? lrg_sprite_sheet_save_rsprite_to_file (sheet, sheet_path, error)
		      : lrg_sprite_sheet_save_to_file (sheet, sheet_path, error)))
			return FALSE;
	}
	self->image_path = g_steal_pointer (&image);
	self->normal_path = g_steal_pointer (&normal);
	self->emissive_path = g_steal_pointer (&emissive);
	return TRUE;
}

const gchar *
lrg_sprite_baker_get_image_path (LrgSpriteBaker *self)
{
	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), NULL);

	return self->image_path;
}

const gchar *
lrg_sprite_baker_get_normal_image_path (LrgSpriteBaker *self)
{
	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), NULL);

	return self->normal_path;
}

const gchar *
lrg_sprite_baker_get_emissive_image_path (LrgSpriteBaker *self)
{
	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), NULL);

	return self->emissive_path;
}

const gchar * const *
lrg_sprite_baker_get_warnings (LrgSpriteBaker *self)
{
	g_return_val_if_fail (LRG_IS_SPRITE_BAKER (self), NULL);

	return (const gchar * const *) self->warnings->pdata;
}
