/* lrg-cinematic-renderer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCinematicRenderer: the film clock, sample averaging, finishing
 * (look, letterbox, guides), exporters, resuming and sound.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#include "lrg-cinematic-renderer.h"
#include "lrg-cinematic-color-private.h"
#include "lrg-camera-rig.h"
#include "lrg-physical-camera.h"
#include "../animation/lrg-sequence-player-private.h"
#include "../audio/lrg-audio-manager.h"
#include "../audio/lrg-sound-bank.h"
#include "../graphics/lrg-hdr-image.h"
#include "../lighting/lrg-environment.h"
#include "../postprocess/lrg-color-lut.h"
#include "../reel/lrg-reel-audio-track.h"
#include "../reel/lrg-reel-gif-exporter.h"
#include "../reel/lrg-reel-seq-exporter.h"
#include "../reel/lrg-reel-video-exporter.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/components/lrg-camera-component.h"

#define MAX_SIZE (16384)
#define MAX_SAMPLES (4096)

/* The audio mix is placed on a millisecond grid, not on frames */
#define AUDIO_TICKS (1000)

/* Title and action safe areas of SMPTE ST 2046-1 */
#define SAFE_ACTION (0.93f)
#define SAFE_TITLE (0.90f)

/* The stamp of an image sequence */
#define STAMP_GROUP "cinematic"
#define STAMP_KEY "settings"

/* An aspect we lent to a camera for the render */
typedef struct
{
	GObject *object;   /* ref */
	gfloat   aspect;
} Lent;

struct _LrgCinematicRenderer
{
	GObject parent_instance;

	LrgWorld3D        *world;
	LrgSequencePlayer *player;
	LrgFrameRenderer  *renderer;
	LrgPhotoLook      *look;
	LrgEntity3D       *camera;
	gchar             *asset_dir;

	gint     width;
	gint     height;
	gdouble  fps;
	gdouble  start;
	gdouble  end;
	guint    motion_samples;
	guint    lens_samples;
	gfloat   letterbox;
	gboolean safe_areas;
	gboolean camera_blends;
	gboolean simulate;

	/* --- while rendering --- */
	gboolean         running;
	LrgReelExporter *exporter;
	GCancellable    *cancellable;    /* borrowed */
	LrgHdrImage     *sample;
	gfloat          *sum;
	GArray          *lent;           /* Lent */
	LrgCamera       *given_camera;   /* the active camera the game had set */
	guint            first;
	guint            total;
	guint            next;           /* frame number */
	gboolean         clock_set;
	gdouble          clock;
};

G_DEFINE_FINAL_TYPE (LrgCinematicRenderer, lrg_cinematic_renderer, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_WORLD,
	PROP_SEQUENCE,
	PROP_FRAME_RENDERER,
	PROP_WIDTH,
	PROP_HEIGHT,
	PROP_FPS,
	PROP_MOTION_SAMPLES,
	PROP_LENS_SAMPLES,
	PROP_LETTERBOX,
	PROP_SAFE_AREAS,
	PROP_CAMERA_BLENDS,
	PROP_SIMULATE,
	PROP_LOOK,
	PROP_ASSET_DIR,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_FRAME_RENDERED,
	SIGNAL_PROGRESS,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_QUARK (lrg-cinematic-error-quark, lrg_cinematic_error)

/* ==========================================================================
 * Colour
 * ========================================================================== */

const gfloat *
lrg_cinematic_srgb_table (void)
{
	static gsize  ready = 0;
	static gfloat table[256];

	if (g_once_init_enter (&ready))
	{
		guint i;

		for (i = 0; i < 256; i++)
		{
			gdouble v = (gdouble) i / 255.0;

			table[i] = (gfloat) ((v <= 0.04045) ? v / 12.92 : pow ((v + 0.055) / 1.055, 2.4));
		}
		g_once_init_leave (&ready, 1);
	}
	return table;
}

const gfloat *
lrg_cinematic_half_table (void)
{
	static gsize   ready = 0;
	static gfloat *table = NULL;

	if (g_once_init_enter (&ready))
	{
		guint i;

		table = g_new0 (gfloat, 65536);
		for (i = 1; i < 0x8000; i++)
		{
			guint   exponent = i >> 10, fraction = i & 0x3ff;
			gdouble v;

			if (exponent == 31)
			{
				table[i] = (fraction == 0) ? LRG_CINEMATIC_HALF_MAX : 0.0f;
				continue;
			}
			v = (exponent == 0) ? ldexp ((gdouble) fraction, -24)
			                    : ldexp ((gdouble) (fraction | 0x400), (gint) exponent - 25);
			v = (v <= 0.04045) ? v / 12.92 : pow ((v + 0.055) / 1.055, 2.4);
			table[i] = (gfloat) MIN (v, (gdouble) LRG_CINEMATIC_HALF_MAX);
		}
		g_once_init_leave (&ready, 1);
	}
	return table;
}

guint8
lrg_cinematic_to_srgb (gfloat linear)
{
	gfloat v;

	if (!(linear > 0.0f))
		return 0;
	if (linear >= 1.0f)
		return 255;
	v = (linear <= 0.0031308f) ? linear * 12.92f : 1.055f * powf (linear, 1.0f / 2.4f) - 0.055f;
	return (guint8) (v * 255.0f + 0.5f);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lent_clear (gpointer data)
{
	g_object_unref (((Lent *) data)->object);
}

static void
lrg_cinematic_renderer_dispose (GObject *object)
{
	LrgCinematicRenderer *self = LRG_CINEMATIC_RENDERER (object);

	if (self->running)
		lrg_cinematic_renderer_finish (self, NULL);
	g_clear_object (&self->player);
	g_clear_object (&self->world);
	g_clear_object (&self->renderer);
	g_clear_object (&self->look);
	g_clear_object (&self->camera);
	g_clear_pointer (&self->asset_dir, g_free);

	G_OBJECT_CLASS (lrg_cinematic_renderer_parent_class)->dispose (object);
}

static void
lrg_cinematic_renderer_get_property (GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	LrgCinematicRenderer *self = LRG_CINEMATIC_RENDERER (object);

	switch (prop_id)
	{
	case PROP_WORLD:          g_value_set_object (value, self->world); break;
	case PROP_SEQUENCE:       g_value_set_object (value, lrg_sequence_player_get_sequence (self->player)); break;
	case PROP_FRAME_RENDERER: g_value_set_object (value, self->renderer); break;
	case PROP_WIDTH:          g_value_set_int (value, self->width); break;
	case PROP_HEIGHT:         g_value_set_int (value, self->height); break;
	case PROP_FPS:            g_value_set_double (value, self->fps); break;
	case PROP_MOTION_SAMPLES: g_value_set_uint (value, self->motion_samples); break;
	case PROP_LENS_SAMPLES:   g_value_set_uint (value, self->lens_samples); break;
	case PROP_LETTERBOX:      g_value_set_float (value, self->letterbox); break;
	case PROP_SAFE_AREAS:     g_value_set_boolean (value, self->safe_areas); break;
	case PROP_CAMERA_BLENDS:  g_value_set_boolean (value, self->camera_blends); break;
	case PROP_SIMULATE:       g_value_set_boolean (value, self->simulate); break;
	case PROP_LOOK:           g_value_set_object (value, self->look); break;
	case PROP_ASSET_DIR:      g_value_set_string (value, self->asset_dir); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_cinematic_renderer_set_property (GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	LrgCinematicRenderer *self = LRG_CINEMATIC_RENDERER (object);

	/* Construct-only first: they are set before anything runs */
	switch (prop_id)
	{
	case PROP_WORLD:
		self->world = g_value_dup_object (value);
		lrg_sequence_player_set_world (self->player, self->world);
		return;
	case PROP_SEQUENCE:
		lrg_sequence_player_set_sequence (self->player, g_value_get_object (value));
		return;
	case PROP_FRAME_RENDERER:
		self->renderer = g_value_dup_object (value);
		return;
	default:
		break;
	}

	g_return_if_fail (!self->running);
	switch (prop_id)
	{
	case PROP_WIDTH:          self->width = g_value_get_int (value); break;
	case PROP_HEIGHT:         self->height = g_value_get_int (value); break;
	case PROP_FPS:            self->fps = g_value_get_double (value); break;
	case PROP_MOTION_SAMPLES: self->motion_samples = g_value_get_uint (value); break;
	case PROP_LENS_SAMPLES:   self->lens_samples = g_value_get_uint (value); break;
	case PROP_LETTERBOX:      self->letterbox = g_value_get_float (value); break;
	case PROP_SAFE_AREAS:     self->safe_areas = g_value_get_boolean (value); break;
	case PROP_CAMERA_BLENDS:  self->camera_blends = g_value_get_boolean (value); break;
	case PROP_SIMULATE:       self->simulate = g_value_get_boolean (value); break;
	case PROP_LOOK:           g_set_object (&self->look, g_value_get_object (value)); break;
	case PROP_ASSET_DIR:
		g_free (self->asset_dir);
		self->asset_dir = g_value_dup_string (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_cinematic_renderer_class_init (LrgCinematicRendererClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	const GParamFlags  once = G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_cinematic_renderer_dispose;
	object_class->get_property = lrg_cinematic_renderer_get_property;
	object_class->set_property = lrg_cinematic_renderer_set_property;

	/**
	 * LrgCinematicRenderer:world:
	 *
	 * The world the sequence plays in.
	 *
	 * Since: 0.34
	 */
	properties[PROP_WORLD] =
		g_param_spec_object ("world", NULL, "The world", LRG_TYPE_WORLD3D, once);

	/**
	 * LrgCinematicRenderer:sequence:
	 *
	 * The sequence that is filmed.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SEQUENCE] =
		g_param_spec_object ("sequence", NULL, "The sequence", LRG_TYPE_SEQUENCE, once);

	/**
	 * LrgCinematicRenderer:frame-renderer:
	 *
	 * What draws the pictures.
	 *
	 * Since: 0.34
	 */
	properties[PROP_FRAME_RENDERER] =
		g_param_spec_object ("frame-renderer", NULL, "What draws the pictures", LRG_TYPE_FRAME_RENDERER, once);

	/**
	 * LrgCinematicRenderer:width:
	 *
	 * Picture width in pixels.
	 *
	 * Since: 0.34
	 */
	properties[PROP_WIDTH] = g_param_spec_int ("width", NULL, "Picture width", 1, MAX_SIZE, 1280, rw);

	/**
	 * LrgCinematicRenderer:height:
	 *
	 * Picture height in pixels.
	 *
	 * Since: 0.34
	 */
	properties[PROP_HEIGHT] = g_param_spec_int ("height", NULL, "Picture height", 1, MAX_SIZE, 720, rw);

	/**
	 * LrgCinematicRenderer:fps:
	 *
	 * Frames per second, 0 for the sequence's.
	 *
	 * Since: 0.34
	 */
	properties[PROP_FPS] =
		g_param_spec_double ("fps", NULL, "Frames per second, 0 for the sequence's", 0.0, 1000.0, 0.0, rw);

	/**
	 * LrgCinematicRenderer:motion-samples:
	 *
	 * Moments averaged while the shutter is open.
	 *
	 * Since: 0.34
	 */
	properties[PROP_MOTION_SAMPLES] =
		g_param_spec_uint ("motion-samples", NULL, "Moments per frame", 1, MAX_SAMPLES, 1, rw);

	/**
	 * LrgCinematicRenderer:lens-samples:
	 *
	 * Pictures averaged per moment.
	 *
	 * Since: 0.34
	 */
	properties[PROP_LENS_SAMPLES] =
		g_param_spec_uint ("lens-samples", NULL, "Pictures per moment", 1, MAX_SAMPLES, 1, rw);

	/**
	 * LrgCinematicRenderer:letterbox:
	 *
	 * Aspect (width over height) the picture is masked to with black bars,
	 * such as 2.39; 0 for no bars.  The camera's view does not change.
	 *
	 * Since: 0.34
	 */
	properties[PROP_LETTERBOX] =
		g_param_spec_float ("letterbox", NULL, "Aspect masked with black bars, 0 for none", 0.0f, 16.0f, 0.0f, rw);

	/**
	 * LrgCinematicRenderer:safe-areas:
	 *
	 * Draws the action (93 %) and title (90 %) safe areas and the centre
	 * into the pictures: for review copies only.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SAFE_AREAS] =
		g_param_spec_boolean ("safe-areas", NULL, "Draw the safe areas", FALSE, rw);

	/**
	 * LrgCinematicRenderer:camera-blends:
	 *
	 * Blends two cameras where their camera cut sections overlap
	 * (lrg_sequence_player_get_camera_blend()); off, it cuts.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CAMERA_BLENDS] =
		g_param_spec_boolean ("camera-blends", NULL, "Blend overlapping camera cuts", TRUE, rw);

	/**
	 * LrgCinematicRenderer:simulate:
	 *
	 * Whether the world runs (physics, component updates) or only its
	 * late update, which moves cameras and rigs.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SIMULATE] =
		g_param_spec_boolean ("simulate", NULL, "Step the world", TRUE, rw);

	/**
	 * LrgCinematicRenderer:look:
	 *
	 * The film look every picture is graded with.
	 *
	 * Since: 0.34
	 */
	properties[PROP_LOOK] =
		g_param_spec_object ("look", NULL, "Film look", LRG_TYPE_PHOTO_LOOK, rw);

	/**
	 * LrgCinematicRenderer:asset-dir:
	 *
	 * Where relative sound files are looked for first.
	 *
	 * Since: 0.34
	 */
	properties[PROP_ASSET_DIR] =
		g_param_spec_string ("asset-dir", NULL, "Directory of relative sound files", NULL, rw);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgCinematicRenderer::frame-rendered:
	 * @self: the renderer
	 * @frame: the frame's number in the whole sequence
	 * @image: the finished picture
	 *
	 * Emitted for every picture before it is exported; handlers may draw
	 * on it (burnt-in timecode).
	 *
	 * Since: 0.34
	 */
	signals[SIGNAL_FRAME_RENDERED] =
		g_signal_new ("frame-rendered", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 2, G_TYPE_UINT, GRL_TYPE_IMAGE);

	/**
	 * LrgCinematicRenderer::progress:
	 * @self: the renderer
	 * @done: frames of the range that are finished
	 * @total: frames of the range
	 *
	 * Emitted after every frame of the range, kept ones of a resumed
	 * render included.
	 *
	 * Since: 0.34
	 */
	signals[SIGNAL_PROGRESS] =
		g_signal_new ("progress", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_UINT);
}

static void
lrg_cinematic_renderer_init (LrgCinematicRenderer *self)
{
	self->player = lrg_sequence_player_new (NULL);
	self->width = 1280;
	self->height = 720;
	self->motion_samples = 1;
	self->lens_samples = 1;
	self->camera_blends = TRUE;
	self->simulate = TRUE;
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

LrgCinematicRenderer *
lrg_cinematic_renderer_new (LrgWorld3D       *world,
                            LrgSequence      *sequence,
                            LrgFrameRenderer *renderer)
{
	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	g_return_val_if_fail (LRG_IS_SEQUENCE (sequence), NULL);
	g_return_val_if_fail (LRG_IS_FRAME_RENDERER (renderer), NULL);

	return (LrgCinematicRenderer *) g_object_new (LRG_TYPE_CINEMATIC_RENDERER, "world", world, "sequence", sequence,
	                                              "frame-renderer", renderer, NULL);
}

LrgSequencePlayer *
lrg_cinematic_renderer_get_player (LrgCinematicRenderer *self)
{
	g_return_val_if_fail (LRG_IS_CINEMATIC_RENDERER (self), NULL);

	return self->player;
}

LrgFrameRenderer *
lrg_cinematic_renderer_get_frame_renderer (LrgCinematicRenderer *self)
{
	g_return_val_if_fail (LRG_IS_CINEMATIC_RENDERER (self), NULL);

	return self->renderer;
}

void
lrg_cinematic_renderer_set_size (LrgCinematicRenderer *self,
                                 gint                  width,
                                 gint                  height)
{
	g_return_if_fail (LRG_IS_CINEMATIC_RENDERER (self));

	g_object_set (self, "width", CLAMP (width, 1, MAX_SIZE), "height", CLAMP (height, 1, MAX_SIZE), NULL);
}

void
lrg_cinematic_renderer_get_size (LrgCinematicRenderer *self,
                                 gint                 *out_width,
                                 gint                 *out_height)
{
	g_return_if_fail (LRG_IS_CINEMATIC_RENDERER (self));

	if (out_width != NULL)
		*out_width = self->width;
	if (out_height != NULL)
		*out_height = self->height;
}

void
lrg_cinematic_renderer_set_fps (LrgCinematicRenderer *self,
                                gdouble               fps)
{
	g_return_if_fail (LRG_IS_CINEMATIC_RENDERER (self));
	g_return_if_fail (isfinite (fps));

	g_object_set (self, "fps", CLAMP (fps, 0.0, 1000.0), NULL);
}

gdouble
lrg_cinematic_renderer_get_fps (LrgCinematicRenderer *self)
{
	g_return_val_if_fail (LRG_IS_CINEMATIC_RENDERER (self), 30.0);

	if (self->fps > 0.0)
		return self->fps;
	return MAX ((gdouble) lrg_sequence_get_fps (lrg_sequence_player_get_sequence (self->player)), 1.0);
}

void
lrg_cinematic_renderer_set_range (LrgCinematicRenderer *self,
                                  gdouble               start,
                                  gdouble               end)
{
	g_return_if_fail (LRG_IS_CINEMATIC_RENDERER (self));
	g_return_if_fail (isfinite (start) && isfinite (end));
	g_return_if_fail (!self->running);

	self->start = MAX (start, 0.0);
	self->end = MAX (end, 0.0);
}

guint
lrg_cinematic_renderer_get_frames (LrgCinematicRenderer *self,
                                   guint                *out_first)
{
	gdouble fps, length, end;
	gdouble first, stop;

	g_return_val_if_fail (LRG_IS_CINEMATIC_RENDERER (self), 0);

	fps = lrg_cinematic_renderer_get_fps (self);
	length = (gdouble) lrg_sequence_get_length (lrg_sequence_player_get_sequence (self->player));
	end = (self->end > 0.0) ? MIN (self->end, length) : length;

	/* Frame n shows the time n / fps; one at the very end is not filmed.
	 * The tolerance forgives lengths that are not exact in a float. */
	first = CLAMP (ceil (self->start * fps - 1e-3), 0.0, (gdouble) G_MAXINT);
	stop = CLAMP (ceil (end * fps - 1e-3), 0.0, (gdouble) G_MAXINT);
	if (out_first != NULL)
		*out_first = (guint) first;
	return (stop > first) ? (guint) (stop - first) : 0;
}

void
lrg_cinematic_renderer_set_samples (LrgCinematicRenderer *self,
                                    guint                 motion,
                                    guint                 lens)
{
	g_return_if_fail (LRG_IS_CINEMATIC_RENDERER (self));

	g_object_set (self, "motion-samples", CLAMP (motion, 1, MAX_SAMPLES),
	              "lens-samples", CLAMP (lens, 1, MAX_SAMPLES), NULL);
}

void
lrg_cinematic_renderer_set_camera (LrgCinematicRenderer *self,
                                   LrgEntity3D          *camera)
{
	g_return_if_fail (LRG_IS_CINEMATIC_RENDERER (self));
	g_return_if_fail (camera == NULL || LRG_IS_ENTITY3D (camera));
	g_return_if_fail (!self->running);

	g_set_object (&self->camera, camera);
}

void
lrg_cinematic_renderer_set_look (LrgCinematicRenderer *self,
                                 LrgPhotoLook         *look)
{
	g_return_if_fail (LRG_IS_CINEMATIC_RENDERER (self));
	g_return_if_fail (look == NULL || LRG_IS_PHOTO_LOOK (look));

	g_object_set (self, "look", look, NULL);
}

LrgPhotoLook *
lrg_cinematic_renderer_get_look (LrgCinematicRenderer *self)
{
	g_return_val_if_fail (LRG_IS_CINEMATIC_RENDERER (self), NULL);

	return self->look;
}

void
lrg_cinematic_renderer_get_picture_rect (LrgCinematicRenderer *self,
                                         GrlRectangle         *out)
{
	gint w, h;

	g_return_if_fail (LRG_IS_CINEMATIC_RENDERER (self));
	g_return_if_fail (out != NULL);

	w = self->width;
	h = self->height;
	if (self->letterbox > 0.0f)
	{
		if ((gfloat) w / (gfloat) h > self->letterbox)
			w = CLAMP ((gint) lroundf ((gfloat) h * self->letterbox), 1, w);
		else
			h = CLAMP ((gint) lroundf ((gfloat) w / self->letterbox), 1, h);
	}
	out->x = (gfloat) ((self->width - w) / 2);
	out->y = (gfloat) ((self->height - h) / 2);
	out->width = (gfloat) w;
	out->height = (gfloat) h;
}

/* ==========================================================================
 * The camera
 * ========================================================================== */

/* Which cameras a frame shows: one, or two and a weight. */
typedef struct
{
	LrgEntity3D *from;     /* NULL without a blend */
	LrgEntity3D *to;       /* NULL: the world's active camera */
	gfloat       weight;
} Cameras;

static void
find_cameras (LrgCinematicRenderer *self,
              Cameras              *out)
{
	const gchar *from = NULL, *to = NULL;

	memset (out, 0, sizeof *out);
	out->weight = 1.0f;
	if (lrg_sequence_player_get_camera_blend (self->player, &from, &to, &out->weight))
	{
		out->to = lrg_sequence_player_resolve_binding (self->player, to);
		if (from != NULL && self->camera_blends)
			out->from = lrg_sequence_player_resolve_binding (self->player, from);
	}
	if (out->from == NULL)
		out->weight = 1.0f;
	if (out->to == NULL)
		out->to = self->camera;
}

static gboolean
take_shot (LrgCinematicRenderer *self,
           const Cameras        *cameras,
           LrgCameraShot        *out)
{
	gfloat fps = (gfloat) lrg_cinematic_renderer_get_fps (self);

	if (cameras->to != NULL)
	{
		if (!lrg_camera_shot_init_from_entity (out, cameras->to, self->width, self->height, fps))
			return FALSE;
	}
	else
	{
		LrgCamera *active = lrg_world3d_get_active_camera (self->world);

		if (active == NULL || !LRG_IS_CAMERA3D (active))
			return FALSE;
		lrg_camera_shot_init_from_camera (out, LRG_CAMERA3D (active), self->width, self->height, fps);
	}
	if (cameras->from != NULL)
	{
		LrgCameraShot from;

		if (lrg_camera_shot_init_from_entity (&from, cameras->from, self->width, self->height, fps))
			lrg_camera_shot_blend (&from, out, cameras->weight, out);
	}
	return TRUE;
}

gboolean
lrg_cinematic_renderer_get_shot (LrgCinematicRenderer *self,
                                 LrgCameraShot        *out)
{
	Cameras cameras;

	g_return_val_if_fail (LRG_IS_CINEMATIC_RENDERER (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	find_cameras (self, &cameras);
	return take_shot (self, &cameras, out);
}

/* The rigs compose for the picture's shape, which the cameras do not know
 * (their own aspect is the game window's): tell them for as long as the
 * render lasts. */
static void
lend_aspect (LrgCinematicRenderer *self,
             GType                 type)
{
	g_autoptr(GPtrArray) found = lrg_world3d_get_components_of_type (self->world, type);
	const gfloat         aspect = MIN ((gfloat) self->width / (gfloat) self->height, 16.0f);
	guint                i;

	for (i = 0; i < found->len; i++)
	{
		Lent lent;

		lent.object = g_ptr_array_index (found, i);
		g_object_get (lent.object, "aspect", &lent.aspect, NULL);
		if (lent.aspect == aspect)
			continue;
		g_object_ref (lent.object);
		g_array_append_val (self->lent, lent);
		g_object_set (lent.object, "aspect", aspect, NULL);
	}
}

/* ==========================================================================
 * The clock
 * ========================================================================== */

/* Moves the sequence and the world to @time. */
static void
clock_to (LrgCinematicRenderer *self,
          gdouble               time)
{
	gdouble delta = time - self->clock;
	gdouble most, scaled;
	guint   parts, i;

	if (!self->clock_set)
	{
		/* The first moment: put everything in place, let time stand still.
		 * scrub() to the same point fires the events that start there. */
		lrg_sequence_player_set_time (self->player, (gfloat) time);
		lrg_sequence_player_scrub (self->player, (gfloat) time);
		lrg_world3d_late_update (self->world, 0.0f);
		self->clock_set = TRUE;
		self->clock = time;
		return;
	}
	if (delta <= 0.0)
		return;
	lrg_sequence_player_scrub (self->player, (gfloat) time);
	self->clock = time;
	if (!self->simulate || lrg_world3d_get_paused (self->world))
	{
		lrg_world3d_late_update (self->world, (gfloat) delta);
		return;
	}
	/* One world step runs only so many fixed ones and drops the rest, so
	 * that a slow game stays playable.  A film must not lose time, also
	 * when the world runs faster than the clock. */
	most = (gdouble) lrg_world3d_get_fixed_step (self->world) * (gdouble) lrg_world3d_get_max_substeps (self->world);
	scaled = delta * MAX ((gdouble) lrg_world3d_get_time_scale (self->world), 0.0);
	parts = (guint) CLAMP (ceil (scaled / MAX (most, 1e-6) - 1e-3), 1.0, 1e6);
	for (i = 0; i < parts; i++)
		lrg_world3d_step (self->world, (gfloat) (delta / (gdouble) parts));
}

static gboolean
cancelled (LrgCinematicRenderer  *self,
           GError               **error)
{
	return self->cancellable != NULL && g_cancellable_set_error_if_cancelled (self->cancellable, error);
}

/*
 * Takes the clock through frame @frame and, with @draw, averages its
 * samples into self->sum.  The steps are the same either way.
 */
static gboolean
film_frame (LrgCinematicRenderer  *self,
            guint                  frame,
            gboolean               draw,
            GError               **error)
{
	gdouble       fps = lrg_cinematic_renderer_get_fps (self);
	gdouble       time = (gdouble) frame / fps;
	gdouble       open;
	Cameras       cameras;
	LrgCameraShot shot;
	/* the world may drop them while it moves */
	g_autoptr(LrgEntity3D) from = NULL;
	g_autoptr(LrgEntity3D) to = NULL;
	gsize         n = (gsize) self->width * (gsize) self->height * 3;
	guint         moments, count, m, l;
	gboolean      have;

	clock_to (self, time);
	find_cameras (self, &cameras);
	g_set_object (&from, cameras.from);
	g_set_object (&to, cameras.to);
	have = take_shot (self, &cameras, &shot);
	if (!have && draw)
	{
		g_set_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_NO_CAMERA,
		             "No camera at frame %u (%.3f s): the sequence has no camera cut there and the world no active camera",
		             frame, time);
		return FALSE;
	}

	open = have ? (gdouble) CLAMP (shot.shutter_angle, 0.0f, 360.0f) / 360.0 / fps : 0.0;
	moments = (open > 0.0) ? self->motion_samples : 1;
	count = moments * self->lens_samples;
	if (draw)
		memset (self->sum, 0, n * sizeof (gfloat));

	for (m = 0; m < moments; m++)
	{
		gdouble now = time + open * (gdouble) m / (gdouble) moments;

		if (cancelled (self, error))
			return FALSE;
		if (m > 0)
		{
			Cameras later;

			clock_to (self, now);
			/* The film is exposed through the cameras it started with:
			 * a cut while the shutter is open waits for the next frame */
			find_cameras (self, &later);
			if (later.from == cameras.from && later.to == cameras.to)
				cameras.weight = later.weight;
			if (!take_shot (self, &cameras, &shot) && draw)
			{
				g_set_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_NO_CAMERA,
				             "The camera went away during frame %u", frame);
				return FALSE;
			}
		}
		for (l = 0; draw && l < self->lens_samples; l++)
		{
			LrgFrameSample sample;
			const gfloat  *src;
			gsize          i;

			if (cancelled (self, error))
				return FALSE;
			lrg_frame_sample_init (&sample, frame, m * self->lens_samples + l, count, now);
			if (!lrg_frame_renderer_render (self->renderer, self->world, &shot, &sample, self->sample, error))
				return FALSE;
			src = lrg_hdr_image_get_data (self->sample, NULL);
			for (i = 0; i < n; i++)
				self->sum[i] += src[i];
		}
	}
	if (draw && count > 1)
	{
		gsize i;

		for (i = 0; i < n; i++)
			self->sum[i] /= (gfloat) count;
	}
	return TRUE;
}

/* ==========================================================================
 * Finishing
 * ========================================================================== */

/* Mixes a colour over one pixel; outside the picture nothing happens. */
static void
blend_pixel (guint8 *pixels,
             gint    width,
             gint    height,
             gint    x,
             gint    y,
             guint8  grey)
{
	guint8 *p;
	guint   i;

	if (x < 0 || y < 0 || x >= width || y >= height)
		return;
	p = pixels + ((gsize) y * (gsize) width + (gsize) x) * 4;
	for (i = 0; i < 3; i++)
		p[i] = (guint8) (((guint) p[i] + (guint) grey * 2) / 3);
}

/* The outline of the middle @part of @r. */
static void
draw_guide (guint8             *pixels,
            gint                width,
            gint                height,
            const GrlRectangle *r,
            gfloat              part)
{
	gint w = (gint) lroundf (r->width * part), h = (gint) lroundf (r->height * part);
	gint x0 = (gint) r->x + ((gint) r->width - w) / 2, y0 = (gint) r->y + ((gint) r->height - h) / 2;
	gint i;

	for (i = 0; i < w; i++)
	{
		blend_pixel (pixels, width, height, x0 + i, y0, 255);
		blend_pixel (pixels, width, height, x0 + i, y0 + h - 1, 255);
	}
	for (i = 1; i < h - 1; i++)
	{
		blend_pixel (pixels, width, height, x0, y0 + i, 255);
		blend_pixel (pixels, width, height, x0 + w - 1, y0 + i, 255);
	}
}

/* self->sum as a picture: encoded, graded, masked. */
static GrlImage *
develop (LrgCinematicRenderer *self,
         guint                 frame)
{
	gsize             n = (gsize) self->width * (gsize) self->height;
	g_autofree guint8 *bytes = g_try_malloc (n * 4);
	GrlImage         *image;
	guint8           *pixels;
	GrlRectangle      open;
	gsize             i;
	gint              x, y;

	if (bytes == NULL)
		return NULL;
	for (i = 0; i < n; i++)
	{
		bytes[i * 4 + 0] = lrg_cinematic_to_srgb (self->sum[i * 3 + 0]);
		bytes[i * 4 + 1] = lrg_cinematic_to_srgb (self->sum[i * 3 + 1]);
		bytes[i * 4 + 2] = lrg_cinematic_to_srgb (self->sum[i * 3 + 2]);
		bytes[i * 4 + 3] = 255;
	}
	image = grl_image_new_from_pixels (self->width, self->height, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, bytes);
	if (image == NULL)
		return NULL;
	if (self->look != NULL && !lrg_photo_look_is_identity (self->look))
		lrg_photo_look_apply_image (self->look, image, frame);

	pixels = grl_image_get_pixels (image, NULL);
	lrg_cinematic_renderer_get_picture_rect (self, &open);
	if (self->letterbox > 0.0f)
	{
		for (y = 0; y < self->height; y++)
		{
			for (x = 0; x < self->width; x++)
			{
				if ((gfloat) y >= open.y && (gfloat) y < open.y + open.height &&
				    (gfloat) x >= open.x && (gfloat) x < open.x + open.width)
					continue;
				memset (pixels + ((gsize) y * (gsize) self->width + (gsize) x) * 4, 0, 3);
			}
		}
	}
	if (self->safe_areas)
	{
		gint cx = (gint) (open.x + open.width * 0.5f), cy = (gint) (open.y + open.height * 0.5f);
		gint arm = MAX (self->height / 40, 3);

		draw_guide (pixels, self->width, self->height, &open, SAFE_ACTION);
		draw_guide (pixels, self->width, self->height, &open, SAFE_TITLE);
		for (x = -arm; x <= arm; x++)
		{
			blend_pixel (pixels, self->width, self->height, cx + x, cy, 255);
			if (x != 0)
				blend_pixel (pixels, self->width, self->height, cx, cy + x, 255);
		}
	}
	return image;
}

/* ==========================================================================
 * Starting and ending a run
 * ========================================================================== */

static gboolean
start_run (LrgCinematicRenderer  *self,
           GError               **error)
{
	g_autoptr(GPtrArray) rigs = NULL;
	LrgCamera           *active;
	guint                i;

	/* Up to 3 GB at the largest size: say so instead of aborting */
	self->sum = g_try_new (gfloat, (gsize) self->width * (gsize) self->height * 3);
	if (self->sum == NULL)
	{
		g_set_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RENDER,
		             "No memory for pictures of %d x %d", self->width, self->height);
		return FALSE;
	}
	if (!lrg_frame_renderer_begin (self->renderer, self->width, self->height, error))
	{
		g_clear_pointer (&self->sum, g_free);
		return FALSE;
	}

	self->running = TRUE;
	self->sample = lrg_hdr_image_new ((guint) self->width, (guint) self->height);
	self->lent = g_array_new (FALSE, FALSE, sizeof (Lent));
	g_array_set_clear_func (self->lent, lent_clear);
	lend_aspect (self, LRG_TYPE_CAMERA_COMPONENT);
	lend_aspect (self, LRG_TYPE_PHYSICAL_CAMERA);
	self->clock = 0.0;
	self->clock_set = FALSE;
	self->next = 0;

	/* The player leaves the world without an active camera of its own
	 * choice.  If the game made one active, it differs from the world's. */
	active = lrg_world3d_get_active_camera (self->world);
	if (active != NULL)
	{
		g_object_ref (active);
		lrg_world3d_set_active_camera (self->world, NULL);
		if (active != lrg_world3d_get_active_camera (self->world))
			self->given_camera = g_object_ref (active);
		lrg_world3d_set_active_camera (self->world, self->given_camera);
		g_object_unref (active);
	}

	/* What the rigs remember from before must not show */
	rigs = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_CAMERA_RIG);
	for (i = 0; i < rigs->len; i++)
		lrg_camera_rig_reset (g_ptr_array_index (rigs, i));
	return TRUE;
}

static void
end_run (LrgCinematicRenderer *self)
{
	guint i;

	lrg_frame_renderer_end (self->renderer);
	lrg_sequence_player_stop (self->player);
	if (self->given_camera != NULL)
		lrg_world3d_set_active_camera (self->world, self->given_camera);
	g_clear_object (&self->given_camera);
	for (i = 0; i < self->lent->len; i++)
	{
		Lent *lent = &g_array_index (self->lent, Lent, i);

		g_object_set (lent->object, "aspect", lent->aspect, NULL);
	}
	g_clear_pointer (&self->lent, g_array_unref);
	g_clear_object (&self->sample);
	g_clear_pointer (&self->sum, g_free);
	g_clear_object (&self->exporter);
	self->running = FALSE;
}

gboolean
lrg_cinematic_renderer_begin (LrgCinematicRenderer  *self,
                              LrgReelExporter       *exporter,
                              GError               **error)
{
	g_return_val_if_fail (LRG_IS_CINEMATIC_RENDERER (self), FALSE);
	g_return_val_if_fail (exporter == NULL || LRG_IS_REEL_EXPORTER (exporter), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	g_return_val_if_fail (!self->running, FALSE);

	self->total = lrg_cinematic_renderer_get_frames (self, &self->first);
	if (self->total == 0)
	{
		g_set_error_literal (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RANGE,
		                     "There is no frame between the start and the end of the range");
		return FALSE;
	}
	if (!start_run (self, error))
		return FALSE;
	if (exporter != NULL)
	{
		if (!lrg_reel_exporter_begin (exporter, self->width, self->height, lrg_cinematic_renderer_get_fps (self),
		                              error))
		{
			end_run (self);
			return FALSE;
		}
		self->exporter = g_object_ref (exporter);
	}
	return TRUE;
}

/* Runs the clock through the frames before @frame. */
static gboolean
roll_to (LrgCinematicRenderer  *self,
         guint                  frame,
         GError               **error)
{
	for (; self->next < frame; self->next++)
	{
		if (cancelled (self, error) || !film_frame (self, self->next, FALSE, error))
			return FALSE;
	}
	return TRUE;
}

/* A signal handler may have called lrg_cinematic_renderer_finish(): then
 * the buffers are gone and the film was stopped. */
static gboolean
still_running (LrgCinematicRenderer  *self,
               GError               **error)
{
	if (self->running)
		return TRUE;
	g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_CANCELLED, "The render was ended by a signal handler");
	return FALSE;
}

/* Draws the frame the clock is at and hands it on. */
static gboolean
shoot (LrgCinematicRenderer  *self,
       GError               **error)
{
	g_autoptr(GrlImage) image = NULL;
	guint               frame = self->next;

	if (!film_frame (self, frame, TRUE, error))
		return FALSE;
	image = develop (self, frame);
	if (image == NULL)
	{
		g_set_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RENDER, "No memory for frame %u", frame);
		return FALSE;
	}
	g_signal_emit (self, signals[SIGNAL_FRAME_RENDERED], 0, frame, image);
	if (!still_running (self, error))
		return FALSE;
	if (self->exporter != NULL && !lrg_reel_exporter_add_frame (self->exporter, image, error))
		return FALSE;
	self->next = frame + 1;
	return TRUE;
}

gboolean
lrg_cinematic_renderer_step (LrgCinematicRenderer  *self,
                             GError               **error)
{
	g_return_val_if_fail (LRG_IS_CINEMATIC_RENDERER (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	g_return_val_if_fail (self->running, FALSE);

	if (self->next >= self->first + self->total)
		return FALSE;
	if (!roll_to (self, self->first, error) || !shoot (self, error))
		return FALSE;
	g_signal_emit (self, signals[SIGNAL_PROGRESS], 0, self->next - self->first, self->total);
	/* Ending it after the last frame is not stopping it */
	return self->next < self->first + self->total && still_running (self, error);
}

gboolean
lrg_cinematic_renderer_finish (LrgCinematicRenderer  *self,
                               GError               **error)
{
	gboolean ok = TRUE;

	g_return_val_if_fail (LRG_IS_CINEMATIC_RENDERER (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!self->running)
		return TRUE;
	if (self->exporter != NULL)
		ok = lrg_reel_exporter_finish (self->exporter, error);
	end_run (self);
	return ok;
}

/* ==========================================================================
 * Whole renders
 * ========================================================================== */

gboolean
lrg_cinematic_renderer_render (LrgCinematicRenderer  *self,
                               LrgReelExporter       *exporter,
                               GCancellable          *cancellable,
                               GError               **error)
{
	g_autoptr(GError) local = NULL;
	gboolean          finished;

	g_return_val_if_fail (LRG_IS_CINEMATIC_RENDERER (self), FALSE);
	g_return_val_if_fail (LRG_IS_REEL_EXPORTER (exporter), FALSE);
	g_return_val_if_fail (cancellable == NULL || G_IS_CANCELLABLE (cancellable), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (LRG_IS_REEL_VIDEO_EXPORTER (exporter) && lrg_reel_video_exporter_get_audio (LRG_REEL_VIDEO_EXPORTER (exporter)) == NULL)
	{
		g_autoptr(LrgWaveData) mix = lrg_cinematic_renderer_mix_audio (self, 48000, 2, &local);

		if (local != NULL)
		{
			g_propagate_error (error, g_steal_pointer (&local));
			return FALSE;
		}
		if (mix != NULL)
			lrg_reel_video_exporter_set_audio (LRG_REEL_VIDEO_EXPORTER (exporter), mix);
	}
	if (!lrg_cinematic_renderer_begin (self, exporter, error))
		return FALSE;
	self->cancellable = cancellable;
	while (lrg_cinematic_renderer_step (self, &local))
		;
	self->cancellable = NULL;

	/* The first failure is the one to report */
	finished = lrg_cinematic_renderer_finish (self, (local == NULL) ? &local : NULL);
	if (local != NULL)
	{
		g_propagate_error (error, g_steal_pointer (&local));
		return FALSE;
	}
	return finished;
}

gboolean
lrg_cinematic_renderer_render_file (LrgCinematicRenderer  *self,
                                    const gchar           *path,
                                    GCancellable          *cancellable,
                                    GError               **error)
{
	g_autoptr(LrgReelExporter) exporter = NULL;
	g_autofree gchar          *lower = NULL;

	g_return_val_if_fail (LRG_IS_CINEMATIC_RENDERER (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	lower = g_ascii_strdown (path, -1);
	if (g_str_has_suffix (lower, ".gif"))
	{
		LrgReelGifExporter *gif = lrg_reel_gif_exporter_new (path, error);

		if (gif == NULL)
			return FALSE;
		lrg_reel_gif_exporter_set_quality (gif, TRUE, TRUE);
		exporter = LRG_REEL_EXPORTER (gif);
	}
	else if (g_str_has_suffix (lower, ".mp4"))
		exporter = LRG_REEL_EXPORTER (lrg_reel_video_exporter_new (path, LRG_REEL_VIDEO_CODEC_H264));
	else if (g_str_has_suffix (lower, ".webm"))
		exporter = LRG_REEL_EXPORTER (lrg_reel_video_exporter_new (path, LRG_REEL_VIDEO_CODEC_VP9));
	else if (g_str_has_suffix (lower, ".mov"))
		exporter = LRG_REEL_EXPORTER (lrg_reel_video_exporter_new (path, LRG_REEL_VIDEO_CODEC_PRORES));
	else
	{
		g_set_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_FORMAT,
		             "'%s' is none of .gif, .mp4, .webm and .mov", path);
		return FALSE;
	}
	return lrg_cinematic_renderer_render (self, exporter, cancellable, error);
}

GrlImage *
lrg_cinematic_renderer_render_still (LrgCinematicRenderer  *self,
                                     guint                  frame,
                                     GError               **error)
{
	GrlImage *image = NULL;
	gdouble   frames;

	g_return_val_if_fail (LRG_IS_CINEMATIC_RENDERER (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	g_return_val_if_fail (!self->running, NULL);

	/* Whatever the range: any frame of the whole, but none after it */
	frames = ceil ((gdouble) lrg_sequence_get_length (lrg_sequence_player_get_sequence (self->player)) *
	               lrg_cinematic_renderer_get_fps (self) - 1e-3);
	if ((gdouble) frame >= frames)
	{
		g_set_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RANGE,
		             "There is no frame %u: the sequence has %.0f", frame, MAX (frames, 0.0));
		return NULL;
	}
	if (!start_run (self, error))
		return NULL;
	if (roll_to (self, frame, error) && film_frame (self, frame, TRUE, error))
	{
		image = develop (self, frame);
		if (image == NULL)
			g_set_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RENDER, "No memory for frame %u", frame);
		else
			g_signal_emit (self, signals[SIGNAL_FRAME_RENDERED], 0, frame, image);
	}
	if (self->running)
		end_run (self);
	return image;
}

/* ==========================================================================
 * Image sequences that can be resumed
 * ========================================================================== */

/* Adds the type and every plain setting of @object to @text, and those of
 * the objects it holds as far as @depth. */
static void
describe_object (GString *text,
                 GObject *object,
                 guint    depth)
{
	g_autofree GParamSpec **specs = NULL;
	guint                   n = 0, i;

	g_string_append_printf (text, "[%s]\n", G_OBJECT_TYPE_NAME (object));
	if (LRG_IS_ENVIRONMENT (object))
	{
		/* It has a text of its own instead of properties */
		g_autofree gchar *data = lrg_environment_to_data (LRG_ENVIRONMENT (object));

		g_string_append_printf (text, "%s\n", data);
		return;
	}
	specs = g_object_class_list_properties (G_OBJECT_GET_CLASS (object), &n);
	for (i = 0; i < n; i++)
	{
		GValue           value = G_VALUE_INIT;
		g_autofree gchar *shown = NULL;
		GType            type = G_PARAM_SPEC_VALUE_TYPE (specs[i]);

		if (!(specs[i]->flags & G_PARAM_READABLE))
			continue;
		if (g_type_is_a (type, G_TYPE_OBJECT) || G_TYPE_IS_INTERFACE (type))
		{
			g_autoptr(GObject) held = NULL;

			if (depth > 0)
				g_object_get (object, specs[i]->name, &held, NULL);
			if (held != NULL)
				describe_object (text, held, depth - 1);
			continue;
		}
		if (g_type_is_a (type, G_TYPE_BOXED) || type == G_TYPE_POINTER)
			continue;
		g_value_init (&value, type);
		g_object_get_property (object, specs[i]->name, &value);
		shown = g_strdup_value_contents (&value);
		g_string_append_printf (text, "%s=%s\n", specs[i]->name, shown);
		g_value_unset (&value);
	}
}

/* A checksum of everything that decides what a frame looks like, as far as
 * it can be seen from here. */
static gchar *
settings_checksum (LrgCinematicRenderer  *self,
                   const gchar           *pattern,
                   LrgReelImageFormat     format,
                   GError               **error)
{
	g_autoptr(GString)   text = g_string_new (NULL);
	g_autoptr(GPtrArray) sequences = _lrg_sequence_player_list_sequences (self->player);
	guint                i;

	g_string_append_printf (text, "pattern=%s\nformat=%d\nsequence-fps=%.6f\n", pattern, (gint) format,
	                        lrg_cinematic_renderer_get_fps (self));
	describe_object (text, G_OBJECT (self), 0);
	/* The renderer a frame renderer wraps has settings of its own */
	describe_object (text, G_OBJECT (self->renderer), 1);
	if (LRG_IS_PHOTO_LOOK (self->look))
	{
		describe_object (text, G_OBJECT (self->look), 0);
		if (lrg_photo_look_get_lut (self->look) != NULL)
		{
			g_autofree gchar *cube = lrg_color_lut_to_cube (lrg_photo_look_get_lut (self->look));

			g_string_append_printf (text, "lut=%s\n", cube);
		}
	}
	if (self->camera != NULL)
		g_string_append_printf (text, "camera=%s\n", lrg_entity3d_get_guid (self->camera));
	/* The sequence and those it plays */
	for (i = 0; i < sequences->len; i++)
	{
		g_autofree gchar *sequence = lrg_sequence_to_data (g_ptr_array_index (sequences, i), error);

		if (sequence == NULL)
			return NULL;
		g_string_append (text, sequence);
	}
	return g_compute_checksum_for_string (G_CHECKSUM_SHA256, text->str, (gssize) text->len);
}

/* The settings the frames in @dir were made with, or %NULL. */
static gchar *
read_stamp (const gchar *dir)
{
	g_autoptr(GKeyFile) file = g_key_file_new ();
	g_autofree gchar   *path = g_build_filename (dir, LRG_CINEMATIC_STAMP_NAME, NULL);

	if (!g_key_file_load_from_file (file, path, G_KEY_FILE_NONE, NULL))
		return NULL;
	return g_key_file_get_string (file, STAMP_GROUP, STAMP_KEY, NULL);
}

static gboolean
write_stamp (const gchar  *dir,
             const gchar  *checksum,
             GError      **error)
{
	g_autoptr(GKeyFile) file = g_key_file_new ();
	g_autofree gchar   *path = g_build_filename (dir, LRG_CINEMATIC_STAMP_NAME, NULL);

	g_key_file_set_string (file, STAMP_GROUP, STAMP_KEY, checksum);
	g_key_file_set_comment (file, NULL, NULL,
	                        " Settings the frames beside this file were rendered with; needed to resume.\n"
	                        " Frames older than this file belong to an earlier film.", NULL);
	return g_key_file_save_to_file (file, path, error);
}

/* Whether the frames in @dir are of the same film. */
static gboolean
check_stamp (const gchar  *dir,
             const gchar  *checksum,
             GError      **error)
{
	g_autofree gchar *old = read_stamp (dir);

	if (old == NULL)
	{
		g_set_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RESUME,
		             "Cannot resume: '%s' has frames but no readable %s", dir, LRG_CINEMATIC_STAMP_NAME);
		return FALSE;
	}
	if (g_strcmp0 (old, checksum) != 0)
	{
		g_set_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RESUME,
		             "Cannot resume: the frames in '%s' were made with other settings", dir);
		return FALSE;
	}
	return TRUE;
}

/*
 * Begins a film in @dir: its pictures of an earlier one go, so that no
 * later resume takes them for new.  Other parts of the same film stay
 * valid (the settings file keeps its age); those of another film are older
 * than the new settings file and do not count from now on.
 */
static gboolean
claim_directory (LrgReelSeqExporter  *exporter,
                 const gchar         *dir,
                 const gchar         *checksum,
                 guint                first,
                 guint                total,
                 GError             **error)
{
	g_autofree gchar *old = read_stamp (dir);
	guint             i;

	for (i = 0; i < total; i++)
	{
		g_autofree gchar *path = lrg_reel_seq_exporter_get_frame_path (exporter, first + i);

		g_unlink (path);
	}
	return g_strcmp0 (old, checksum) == 0 || write_stamp (dir, checksum, error);
}

/* Whether @pattern is a file name with one frame number and nothing else
 * printf() would want an argument for. */
static gboolean
pattern_is_safe (const gchar *pattern)
{
	const gchar *p;
	guint        numbers = 0;

	for (p = pattern; *p != '\0'; p++)
	{
		if (G_IS_DIR_SEPARATOR (*p))
			return FALSE;
		if (*p != '%')
			continue;
		p++;
		if (*p == '%')
			continue;
		while (*p == '0' || *p == '-' || *p == '+' || *p == ' ')
			p++;
		/* a width of at most two digits: a file name is not longer */
		if (g_ascii_isdigit (*p))
			p++;
		if (g_ascii_isdigit (*p))
			p++;
		if (*p != 'd' && *p != 'i')
			return FALSE;
		numbers++;
	}
	return numbers == 1;
}

/* When @path was last written, in microseconds; -1 when it is not there. */
static gint64
written_at (const gchar *path)
{
	g_autoptr(GFile)     file = g_file_new_for_path (path);
	g_autoptr(GFileInfo) info = NULL;

	info = g_file_query_info (file, G_FILE_ATTRIBUTE_TIME_MODIFIED "," G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC,
	                          G_FILE_QUERY_INFO_NONE, NULL, NULL);
	if (info == NULL)
		return -1;
	return (gint64) g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED) * G_USEC_PER_SEC +
	       (gint64) g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC);
}

/* Whether @path is a readable picture of the right size. */
static gboolean
frame_is_whole (LrgCinematicRenderer *self,
                const gchar          *path)
{
	g_autoptr(GrlImage) image = NULL;

	if (!g_file_test (path, G_FILE_TEST_IS_REGULAR))
		return FALSE;
	image = grl_image_new_from_file (path);
	return image != NULL && grl_image_get_width (image) == self->width && grl_image_get_height (image) == self->height;
}

gboolean
lrg_cinematic_renderer_render_images (LrgCinematicRenderer  *self,
                                      const gchar           *dir,
                                      const gchar           *pattern,
                                      LrgReelImageFormat     format,
                                      gboolean               resume,
                                      GCancellable          *cancellable,
                                      GError               **error)
{
	g_autoptr(LrgReelSeqExporter) exporter = NULL;
	g_autoptr(GError)             local = NULL;
	g_autofree gchar             *checksum = NULL;
	g_autofree gboolean          *keep = NULL;
	guint                         first, total, i, done = 0;
	gint                          newest = -1;
	gboolean                      have_frames = FALSE;

	g_return_val_if_fail (LRG_IS_CINEMATIC_RENDERER (self), FALSE);
	g_return_val_if_fail (dir != NULL && pattern != NULL, FALSE);
	g_return_val_if_fail (cancellable == NULL || G_IS_CANCELLABLE (cancellable), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	g_return_val_if_fail (!self->running, FALSE);

	if (!pattern_is_safe (pattern))
	{
		g_set_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_FORMAT,
		             "'%s' is not a file name with one frame number, such as frame_%%05d", pattern);
		return FALSE;
	}
	exporter = lrg_reel_seq_exporter_new (dir, pattern, format);
	total = lrg_cinematic_renderer_get_frames (self, &first);
	keep = g_try_new0 (gboolean, MAX (total, 1));
	if (keep == NULL)
	{
		g_set_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RANGE, "%u frames are too many", total);
		return FALSE;
	}

	/* --- What is already there ------------------------------------------- */
	if (resume)
	{
		g_autofree gchar *stamp_path = g_build_filename (dir, LRG_CINEMATIC_STAMP_NAME, NULL);
		const gint64      started = written_at (stamp_path);
		gint64            newest_time = G_MININT64;

		for (i = 0; i < total; i++)
		{
			g_autofree gchar *path = lrg_reel_seq_exporter_get_frame_path (exporter, first + i);
			const gint64      stamp = written_at (path);

			if (stamp < 0)
				continue;
			have_frames = TRUE;
			/* Older than the settings: left there by another film, which
			 * this one had begun to replace */
			if (stamp < started)
				continue;
			keep[i] = frame_is_whole (self, path);
			/* The one written last; of several at one time, the later
			 * frame */
			if (stamp >= newest_time)
			{
				newest_time = stamp;
				newest = (gint) i;
			}
		}
	}
	checksum = settings_checksum (self, pattern, format, error);
	if (checksum == NULL)
		return FALSE;
	if (g_mkdir_with_parents (dir, 0755) != 0)
	{
		g_set_error (error, LRG_REEL_EXPORTER_ERROR, LRG_REEL_EXPORTER_ERROR_OPEN,
		             "failed to create output directory: %s", dir);
		return FALSE;
	}
	if (have_frames && !check_stamp (dir, checksum, error))
		return FALSE;

	/* An interruption may have cut the last one short */
	if (newest >= 0)
		keep[newest] = FALSE;

	/* --- The rest ---------------------------------------------------------- */
	if (!lrg_cinematic_renderer_begin (self, LRG_REEL_EXPORTER (exporter), error))
		return FALSE;
	/* Only now: a render that cannot start leaves the old one alone */
	if (!have_frames && !claim_directory (exporter, dir, checksum, first, total, error))
	{
		lrg_cinematic_renderer_finish (self, NULL);
		return FALSE;
	}
	self->cancellable = cancellable;
	for (i = 0; i < total; i++)
	{
		if (cancelled (self, &local))
			break;
		if (!keep[i])
		{
			lrg_reel_seq_exporter_set_index (exporter, first + i);
			if (!roll_to (self, first + i, &local) || !shoot (self, &local))
				break;
		}
		g_signal_emit (self, signals[SIGNAL_PROGRESS], 0, ++done, total);
		if (done < total && !still_running (self, &local))
			break;
	}
	self->cancellable = NULL;
	lrg_cinematic_renderer_finish (self, (local == NULL) ? &local : NULL);
	if (local != NULL)
	{
		g_propagate_error (error, g_steal_pointer (&local));
		return FALSE;
	}
	return TRUE;
}

/* ==========================================================================
 * Sound
 * ========================================================================== */

/* The file behind a sound name, and the volume its bank gives it. */
static gchar *
find_sound (LrgCinematicRenderer  *self,
            const gchar           *name,
            gdouble               *volume,
            GError               **error)
{
	const gchar *colon = strchr (name, ':');
	const gchar *dirs[2];
	guint        i;

	/* The same rule the player has: "bank:sound", else a file */
	if (colon != NULL && colon != name)
	{
		g_autofree gchar *bank_name = g_strndup (name, (gsize) (colon - name));
		LrgSoundBank     *bank = lrg_audio_manager_get_bank (lrg_audio_manager_get_default (), bank_name);
		const gchar      *file = (bank != NULL) ? lrg_sound_bank_get_file (bank, colon + 1) : NULL;

		if (file == NULL)
		{
			g_set_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_AUDIO,
			             "No sound '%s': its bank is not loaded or does not have it", name);
			return NULL;
		}
		*volume *= (gdouble) lrg_sound_bank_get_volume (bank);
		if (g_path_is_absolute (file) || lrg_sound_bank_get_base_path (bank) == NULL)
			return g_strdup (file);
		return g_build_filename (lrg_sound_bank_get_base_path (bank), file, NULL);
	}

	if (g_path_is_absolute (name))
		return g_strdup (name);
	dirs[0] = self->asset_dir;
	dirs[1] = lrg_sequence_get_base_dir (lrg_sequence_player_get_sequence (self->player));
	for (i = 0; i < G_N_ELEMENTS (dirs); i++)
	{
		g_autofree gchar *path = NULL;

		if (dirs[i] == NULL)
			continue;
		path = g_build_filename (dirs[i], name, NULL);
		if (g_file_test (path, G_FILE_TEST_IS_REGULAR))
			return g_steal_pointer (&path);
	}
	return g_strdup (name);
}

LrgWaveData *
lrg_cinematic_renderer_mix_audio (LrgCinematicRenderer  *self,
                                  guint                  sample_rate,
                                  guint                  channels,
                                  GError               **error)
{
	g_autoptr(GPtrArray)         cues = NULL;
	g_autoptr(LrgReelAudioTrack) track = NULL;
	guint                        first, total, i;
	gdouble                      fps, from, to;

	g_return_val_if_fail (LRG_IS_CINEMATIC_RENDERER (self), NULL);
	g_return_val_if_fail (sample_rate > 0 && channels > 0, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	fps = lrg_cinematic_renderer_get_fps (self);
	total = lrg_cinematic_renderer_get_frames (self, &first);
	if (total == 0)
		return NULL;
	from = (gdouble) first / fps;
	to = (gdouble) (first + total) / fps;
	if ((to - from) * MAX ((gdouble) AUDIO_TICKS, (gdouble) sample_rate) > (gdouble) G_MAXINT)
	{
		g_set_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_AUDIO,
		             "%.0f s are too long to mix at %u Hz", to - from, sample_rate);
		return NULL;
	}

	track = lrg_reel_audio_track_new ((gdouble) AUDIO_TICKS);
	cues = lrg_sequence_player_get_audio_cues (self->player);
	for (i = 0; i < cues->len; i++)
	{
		const LrgSequenceSection *s = g_ptr_array_index (cues, i);
		g_autoptr(LrgWaveData)    wave = NULL;
		g_autoptr(GError)         local = NULL;
		g_autofree gchar         *path = NULL;
		gdouble                   start = (gdouble) s->start;
		gdouble                   volume = (gdouble) s->weight;
		gdouble                   skip, stop;

		if (start >= to || (s->duration > 0.0f && start + (gdouble) s->duration <= from) || s->name == NULL)
			continue;
		path = find_sound (self, s->name, &volume, error);
		if (path == NULL)
			return NULL;
		wave = lrg_wave_data_new_from_file (path, &local);
		if (wave == NULL)
		{
			g_set_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_AUDIO, "Cannot read the sound '%s': %s",
			             path, (local != NULL) ? local->message : "unknown error");
			return NULL;
		}
		/* A sound already playing when the range starts is joined midway */
		skip = MAX (from - start, 0.0);
		stop = (s->duration > 0.0f) ? (gdouble) s->duration : 0.0;
		if (skip >= (gdouble) lrg_wave_data_get_duration (wave))
			continue;
		lrg_reel_audio_track_add (track, wave, (gint) lround ((start + skip - from) * AUDIO_TICKS), volume, skip, stop);
	}
	if (lrg_reel_audio_track_get_n_clips (track) == 0)
		return NULL;
	return lrg_reel_audio_track_mix (track, sample_rate, channels,
	                                 MAX ((guint) lround ((to - from) * AUDIO_TICKS), 1), error);
}
