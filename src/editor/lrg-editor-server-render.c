/* lrg-editor-server-render.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The render.* IPC methods: a path traced still of the open level, and a
 * sequence filmed to images, a GIF or a video.  The Render panel starts its
 * jobs through the same function.
 *
 * A render works on a world of its own, made from a copy of the level, so
 * editing goes on meanwhile.  The copy has no scripts and no sound sources:
 * scripts run on the main thread only, and a render must not be heard.
 * Path tracing happens on a job's thread.  A film drawn on the GPU has to
 * stay on the thread of the window: the application draws one frame of it
 * per frame of its own (editor_render_pump()).
 */

#include "config.h"

#include "lrg-editor-server-params-private.h"
#include "lrg-editor-server-private.h"
#include "lrg-editor.h"
#include "../animation/lrg-sequence.h"
#include "../cinematic/lrg-camera-rig.h"
#include "../cinematic/lrg-camera-shot.h"
#include "../cinematic/lrg-cinematic-renderer.h"
#include "../cinematic/lrg-path-tracer-frame-renderer.h"
#include "../cinematic/lrg-world3d-frame-renderer.h"
#include "../core/lrg-engine.h"
#include "../graphics/lrg-sky-dome.h"
#include "../level/lrg-level.h"
#include "../level/lrg-level-instantiate.h"
#include "../level/lrg-level-serializer.h"
#include "../level/lrg-node.h"
#include "../level/lrg-node-visual.h"
#include "../lighting/lrg-path-tracer.h"
#include "../photomode/lrg-photo-look.h"
#include "../reel/lrg-reel-gif-exporter.h"
#include "../reel/lrg-reel-seq-exporter.h"
#include "../reel/lrg-reel-video-exporter.h"
#include "../world3d/lrg-render-quality.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "../world3d/components/lrg-camera-component.h"

#include <raylib.h>

#define FILM_KEY   "lrg-editor-gpu-film"
/* a path traced pixel needs about 250 bytes while it renders */
#define MAX_PIXELS (16 * 1024 * 1024)

/* ==========================================================================
 * The copy of the level
 * ========================================================================== */

static gboolean
silence_node (LrgNode  *node,
              gpointer  user_data)
{
	LrgNodeVisual *visual = lrg_node_get_visual (node);

	while (lrg_node_get_scripts (node)->len > 0)
		lrg_node_remove_script_at (node, 0);
	if (visual != NULL && lrg_node_visual_get_kind (visual) == LRG_NODE_VISUAL_AUDIO_EMITTER)
		lrg_node_visual_set_kind (visual, LRG_NODE_VISUAL_NONE);
	return TRUE;
}

/* Whether PATH lies below DIR. */
static gboolean
is_below (const gchar *path,
          const gchar *dir)
{
	gsize n = strlen (dir);

	return g_str_has_prefix (path, dir) && (path[n] == G_DIR_SEPARATOR || (n > 0 && dir[n - 1] == G_DIR_SEPARATOR));
}

/* The open level, or the file "level", as a world; *base_dir is where its
 * relative paths start. */
static LrgWorld3D *
make_world (LrgEditorServer  *server,
            JsonObject       *params,
            LrgLevel        **out_level,
            gchar           **base_dir,
            GError          **error)
{
	LrgEditor                     *editor = lrg_editor_server_get_editor (server);
	const gchar                   *project = lrg_editor_server_get_project_dir (server);
	g_autoptr(LrgLevelSerializer)  serializer = lrg_level_serializer_new ();
	g_autoptr(LrgLevel)            level = NULL;
	g_autoptr(LrgWorld3D)          world = NULL;
	g_autoptr(GError)              local = NULL;
	g_autofree gchar              *file = NULL;
	g_autofree gchar              *dir = NULL;

	if (!sp_in_file (server, params, "level", FALSE, &file, error))
		return NULL;
	/* the engine's registry makes the level's components; an editor that
	 * never played has not started it */
	if (lrg_engine_get_registry (lrg_engine_get_default ()) == NULL &&
	    !lrg_engine_startup (lrg_engine_get_default (), &local))
		return sp_fail (error, local);
	lrg_level_serializer_set_project_root (serializer, project);
	if (file != NULL)
		level = lrg_level_serializer_load_from_file (serializer, file, &local);
	else
	{
		g_autofree gchar *data = lrg_editor_serialize (editor);

		file = g_strdup (lrg_editor_get_path (editor));
		level = lrg_level_serializer_load_from_data (serializer, data, -1, &local);
	}
	if (level == NULL)
		return sp_fail (error, local);
	if (project != NULL && (file == NULL || is_below (file, project)))
		dir = g_strdup (project);
	else if (file != NULL)
		dir = g_path_get_dirname (file);
	else
		dir = g_get_current_dir ();

	lrg_node_foreach (lrg_level_get_root (level), silence_node, NULL);
	/* the level's mixer would replace the one in use */
	lrg_level_set_audio_mixer (level, NULL);
	world = lrg_world3d_new ();
	if (!lrg_level_instantiate_3d_with_base_dir (level, world, NULL, dir, &local))
		return sp_fail (error, local);
	*base_dir = g_steal_pointer (&dir);
	*out_level = g_steal_pointer (&level);
	return g_steal_pointer (&world);
}

static LrgEnvironment *
plain_sky (void)
{
	LrgEnvironment        *environment = lrg_environment_new ();
	g_autoptr(LrgSkyDome)  dome = lrg_sky_dome_new ();

	lrg_environment_set_sky_source (environment, LRG_ENVIRONMENT_SKY_DOME);
	lrg_environment_set_sky_dome (environment, dome);
	return environment;
}

static gboolean
read_size (JsonObject  *params,
           gint        *width,
           gint        *height,
           GError     **error)
{
	if (!sp_int (params, "width", 1, 8192, width, error) || !sp_int (params, "height", 1, 8192, height, error))
		return FALSE;
	if ((gint64) *width * *height > MAX_PIXELS)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS,
		                     "'width' times 'height' may be at most 16 million pixels");
		return FALSE;
	}
	return TRUE;
}

/* ==========================================================================
 * Stills
 * ========================================================================== */

typedef struct
{
	LrgWorld3D            *world;
	LrgLevel              *level;
	LrgPathTracer         *tracer;
	LrgCameraShot          shot;
	gchar                 *output;
	LrgTonemapOperator     tonemap;
	gfloat                 exposure;
	gint64                 last_preview;
	LrgEditorJob          *job;       /* borrowed, while it runs */
} Still;

static void
still_free (gpointer data)
{
	Still *still = data;

	g_clear_object (&still->tracer);
	g_clear_object (&still->world);
	g_clear_object (&still->level);
	g_free (still->output);
	g_free (still);
}

/* On the job's thread. */
static void
on_still_progress (LrgPathTracer *tracer,
                   gdouble        fraction,
                   guint          samples,
                   Still         *still)
{
	g_autofree gchar *stage = g_strdup_printf ("%u samples per pixel", samples);
	gint64            now = g_get_monotonic_time ();

	lrg_editor_job_report (still->job, fraction * 0.98, stage);
	if (samples > 0 && now - still->last_preview > G_USEC_PER_SEC)
	{
		g_autoptr(GrlImage) image = lrg_path_tracer_to_image (tracer, still->tonemap, still->exposure);

		if (image != NULL)
			lrg_editor_job_set_preview (still->job, image);
		still->last_preview = g_get_monotonic_time ();
	}
}

static gboolean
still_run (LrgEditorJob  *job,
           GCancellable  *cancellable,
           gpointer       user_data,
           GError       **error)
{
	Still               *still = user_data;
	g_autoptr(GrlImage)  image = NULL;
	JsonObject          *result;

	still->job = job;
	lrg_editor_job_report (job, 0.0, "Reading the level");
	lrg_path_tracer_add_world (still->tracer, still->world);
	if (lrg_world3d_get_environment (still->world) == NULL)
	{
		g_autoptr(LrgEnvironment) sky = plain_sky ();

		lrg_path_tracer_set_environment (still->tracer, sky);
	}
	/* after the world, which brings a camera of its own */
	lrg_path_tracer_set_shot (still->tracer, &still->shot, NULL);
	g_signal_connect (still->tracer, "progress", G_CALLBACK (on_still_progress), still);
	if (!lrg_path_tracer_render (still->tracer, cancellable, error))
		return FALSE;

	image = lrg_path_tracer_to_image (still->tracer, still->tonemap, still->exposure);
	if (image == NULL)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED, "The render has no picture");
		return FALSE;
	}
	lrg_editor_job_set_preview (job, image);
	if (g_str_has_suffix (still->output, ".hdr"))
	{
		g_autoptr(LrgHdrImage) hdr = lrg_hdr_canvas_to_hdr_image (
			lrg_path_tracer_get_canvas (still->tracer, LRG_PATH_TRACER_OUTPUT_COLOR));

		if (!lrg_hdr_image_save_to_file (hdr, still->output, error))
			return FALSE;
	}
	else if (!grl_image_export (image, still->output))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "Cannot write %s", still->output);
		return FALSE;
	}
	result = json_object_new ();
	json_object_set_string_member (result, "output", still->output);
	json_object_set_int_member (result, "width", grl_image_get_width (image));
	json_object_set_int_member (result, "height", grl_image_get_height (image));
	json_object_set_int_member (result, "samples", lrg_path_tracer_get_samples (still->tracer));
	json_object_set_int_member (result, "triangles", (gint64) lrg_path_tracer_get_n_triangles (still->tracer));
	json_object_set_int_member (result, "lights", lrg_path_tracer_get_n_lights (still->tracer));
	json_object_set_double_member (result, "seconds", lrg_path_tracer_get_render_time (still->tracer));
	lrg_editor_job_set_result (job, sp_node (result));
	return TRUE;
}

/* The shot from "camera" (a node), from "position" and "target", or from the
 * level's active camera. */
static gboolean
read_shot (LrgEditorServer  *server,
           JsonObject       *params,
           LrgWorld3D       *world,
           gint              width,
           gint              height,
           LrgCameraShot    *shot,
           GError          **error)
{
	LrgEditor   *editor = lrg_editor_server_get_editor (server);
	const gchar *name;
	gboolean     has_position = FALSE, has_target = FALSE, has_up = FALSE;
	gfloat       position[3], target[3] = { 0.0f, 0.0f, 0.0f }, up[3];
	gdouble      v;

	if (!sp_str (params, "camera", FALSE, &name, error) ||
	    !sp_vec (params, "position", 3, position, &has_position, error) ||
	    !sp_vec (params, "target", 3, target, &has_target, error) || !sp_vec (params, "up", 3, up, &has_up, error))
		return FALSE;
	if (has_position)
	{
		lrg_camera_shot_init (shot, width, height);
		memcpy (shot->view.position, position, sizeof position);
		memcpy (shot->view.target, target, sizeof target);
		if (has_up)
			memcpy (shot->view.up, up, sizeof up);
		v = shot->view.fovy;
		if (!sp_num (params, "fov", 1.0, 170.0, &v, error))
			return FALSE;
		shot->view.fovy = (gfloat) v;
		v = 0.0;
		if (!sp_num (params, "ortho_height", 0.0, 1e6, &v, error))
			return FALSE;
		if (v > 0.0)
		{
			shot->view.orthographic = TRUE;
			shot->view.ortho_height = (gfloat) v;
		}
	}
	else if (name != NULL)
	{
		/* "level" may name another file: then only names help */
		LrgNode     *node = sp_has (params, "level") ? NULL : lrg_editor_find_node (editor, name);
		LrgEntity3D *entity = node != NULL ? lrg_world3d_find_by_guid (world, lrg_node_get_guid (node))
		                                   : lrg_world3d_find_by_path (world, name);

		if (entity == NULL)
			entity = lrg_world3d_find_by_name (world, name);
		if (entity == NULL)
		{
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No node '%s'", name);
			return FALSE;
		}
		/* where its rigs put it */
		lrg_camera_rig_update_entity (entity, 0.0f);
		if (!lrg_camera_shot_init_from_entity (shot, entity, width, height, 24.0f))
		{
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS,
			             "Node '%s' is not a camera", name);
			return FALSE;
		}
	}
	else
	{
		LrgCamera *camera = lrg_world3d_get_active_camera (world);

		if (camera == NULL || !LRG_IS_CAMERA3D (camera))
		{
			g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS,
			                     "The level has no camera: give 'camera', or 'position' and 'target'");
			return FALSE;
		}
		lrg_camera_shot_init_from_camera (shot, LRG_CAMERA3D (camera), width, height, 24.0f);
	}
	/* a lens of its own */
	v = shot->f_number;
	if (!sp_num (params, "f_number", 0.0, 128.0, &v, error))
		return FALSE;
	shot->f_number = (gfloat) v;
	v = shot->focus_distance;
	if (!sp_num (params, "focus_distance", 0.001, 1e6, &v, error))
		return FALSE;
	shot->focus_distance = (gfloat) v;
	return TRUE;
}

static LrgEditorJob *
start_still (LrgEditorServer  *server,
             JsonObject       *params,
             GError          **error)
{
	static const gchar *const exts[] = { ".png", ".hdr", NULL };
	Still                    *still = g_new0 (Still, 1);
	LrgEditorJob             *job;
	LrgPathTracerSettings    *settings;
	g_autofree gchar         *base_dir = NULL;
	g_autofree gchar         *label = NULL;
	g_autofree gchar         *name = NULL;
	g_autoptr(GError)         local = NULL;
	gint                      width = 640, height = 360, samples = 64, seed = 1, bounces = 8;
	gint                      tonemap = LRG_TONEMAP_OPERATOR_ACES;
	gdouble                   time_limit = 0.0, exposure = 0.0;
	gboolean                  denoise = TRUE, transparent = FALSE;

	if (!sp_out_file (server, params, "output", TRUE, exts, &still->output, error) ||
	    !read_size (params, &width, &height, error) || !sp_int (params, "samples", 1, 65536, &samples, error) ||
	    !sp_int (params, "seed", 0, G_MAXINT, &seed, error) ||
	    !sp_int (params, "max_bounces", 0, 64, &bounces, error) ||
	    !sp_num (params, "time_limit", 0.0, 86400.0, &time_limit, error) ||
	    !sp_num (params, "exposure", -20.0, 20.0, &exposure, error) ||
	    !sp_enum (params, "tonemap", LRG_TYPE_TONEMAP_OPERATOR, &tonemap, error) ||
	    !sp_bool (params, "denoise", &denoise, error) || !sp_bool (params, "transparent", &transparent, error))
		goto fail;
	still->world = make_world (server, params, &still->level, &base_dir, error);
	if (still->world == NULL || !read_shot (server, params, still->world, width, height, &still->shot, error))
		goto fail;

	still->tracer = lrg_path_tracer_new ();
	settings = lrg_path_tracer_get_settings (still->tracer);
	g_object_set (settings, "width", (guint) width, "height", (guint) height, "samples", (guint) samples,
	              "seed", (guint) seed, "max-bounces", (guint) bounces, "time-limit", (gfloat) time_limit,
	              "denoise", denoise, "transparent-background", transparent, NULL);
	lrg_path_tracer_set_base_dir (still->tracer, base_dir);
	still->tonemap = (LrgTonemapOperator) tonemap;
	still->exposure = still->shot.exposure + (gfloat) exposure;

	name = g_path_get_basename (still->output);
	label = g_strdup_printf ("Path trace %s", name);
	job = lrg_editor_job_start (lrg_editor_server_get_editor (server), "render.still", label, still_run, still,
	                            still_free, &local);
	if (job == NULL)
		return sp_fail (error, local);
	return job;

fail:
	still_free (still);
	return NULL;
}

/* ==========================================================================
 * Films
 * ========================================================================== */

typedef struct
{
	LrgWorld3D            *world;
	LrgLevel              *level;
	LrgSequence           *sequence;
	LrgWorld3DRenderer    *renderer;    /* GPU films */
	LrgCinematicRenderer  *film;
	LrgReelExporter       *exporter;    /* GPU films */
	gchar                 *output;
	gboolean               directory;
	gboolean               resume;
	guint                  frames;
	gint64                 started;
	gint64                 last_preview;
	LrgEditorJob          *job;
} Film;

static void
film_free (gpointer data)
{
	Film *film = data;

	if (film->renderer != NULL)
		lrg_world3d_renderer_release (film->renderer);
	g_clear_object (&film->film);
	g_clear_object (&film->exporter);
	g_clear_object (&film->renderer);
	g_clear_object (&film->sequence);
	g_clear_object (&film->world);
	g_clear_object (&film->level);
	g_free (film->output);
	g_free (film);
}

static void
on_film_progress (LrgCinematicRenderer *renderer,
                  guint                 done,
                  guint                 total,
                  Film                 *film)
{
	g_autofree gchar *stage = g_strdup_printf ("Frame %u of %u", done, total);

	film->frames = done;
	lrg_editor_job_report (film->job, total > 0 ? (gdouble) done / (gdouble) total : 0.0, stage);
}

static void
on_film_frame (LrgCinematicRenderer *renderer,
               guint                 frame,
               GrlImage             *image,
               Film                 *film)
{
	gint64 now = g_get_monotonic_time ();

	if (now - film->last_preview < G_USEC_PER_SEC / 2)
		return;
	film->last_preview = now;
	lrg_editor_job_set_preview (film->job, image);
}

static void
film_result (Film *film)
{
	JsonObject *result = json_object_new ();
	gint        width = 0, height = 0;

	lrg_cinematic_renderer_get_size (film->film, &width, &height);
	json_object_set_string_member (result, "output", film->output);
	json_object_set_int_member (result, "frames", film->frames);
	json_object_set_double_member (result, "fps", lrg_cinematic_renderer_get_fps (film->film));
	json_object_set_int_member (result, "width", width);
	json_object_set_int_member (result, "height", height);
	json_object_set_double_member (result, "seconds",
	                               (gdouble) (g_get_monotonic_time () - film->started) / (gdouble) G_USEC_PER_SEC);
	lrg_editor_job_set_result (film->job, sp_node (result));
}

/* A path traced film, on the job's thread. */
static gboolean
film_run (LrgEditorJob  *job,
          GCancellable  *cancellable,
          gpointer       user_data,
          GError       **error)
{
	Film     *film = user_data;
	gboolean  ok;

	film->job = job;
	film->started = g_get_monotonic_time ();
	lrg_editor_job_report (job, 0.0, "Starting");
	g_signal_connect (film->film, "progress", G_CALLBACK (on_film_progress), film);
	g_signal_connect (film->film, "frame-rendered", G_CALLBACK (on_film_frame), film);
	if (film->directory)
		ok = lrg_cinematic_renderer_render_images (film->film, film->output, "frame_%05d", LRG_REEL_IMAGE_FORMAT_PNG,
		                                           film->resume, cancellable, error);
	else
		ok = lrg_cinematic_renderer_render_file (film->film, film->output, cancellable, error);
	if (ok)
		film_result (film);
	return ok;
}

/* lrg_cinematic_renderer_render_file() blocks; a GPU film needs the
 * exporter itself. */
static LrgReelExporter *
make_exporter (const gchar  *path,
               gboolean      directory,
               GError      **error)
{
	g_autofree gchar *lower = g_ascii_strdown (path, -1);

	if (directory)
	{
		if (g_mkdir_with_parents (path, 0755) != 0)
		{
			g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno), "Cannot create %s", path);
			return NULL;
		}
		return LRG_REEL_EXPORTER (lrg_reel_seq_exporter_new (path, "frame_%05d", LRG_REEL_IMAGE_FORMAT_PNG));
	}
	if (g_str_has_suffix (lower, ".gif"))
	{
		LrgReelGifExporter *gif = lrg_reel_gif_exporter_new (path, error);

		if (gif != NULL)
			lrg_reel_gif_exporter_set_quality (gif, TRUE, TRUE);
		return (LrgReelExporter *) gif;
	}
	return LRG_REEL_EXPORTER (lrg_reel_video_exporter_new (
		path, g_str_has_suffix (lower, ".webm") ? LRG_REEL_VIDEO_CODEC_VP9
		      : g_str_has_suffix (lower, ".mov") ? LRG_REEL_VIDEO_CODEC_PRORES : LRG_REEL_VIDEO_CODEC_H264));
}

/* Ends the GPU film of an editor; ERROR as for lrg_editor_job_finish(). */
static void
end_gpu_film (LrgEditor *editor,
              Film      *film,
              GError    *error)
{
	g_autoptr(GError) local = NULL;
	LrgEditorJob     *job = film->job;

	if (!lrg_cinematic_renderer_finish (film->film, &local) && error == NULL)
		error = local;
	if (error == NULL)
		film_result (film);
	g_object_ref (job);
	/* frees the film, with its GPU resources */
	g_object_set_data (G_OBJECT (editor), FILM_KEY, NULL);
	lrg_editor_job_finish (job, error);
	g_object_unref (job);
}

gboolean
editor_render_pump (LrgEditor *editor)
{
	Film              *film = g_object_get_data (G_OBJECT (editor), FILM_KEY);
	g_autoptr(GError)  error = NULL;

	if (film == NULL)
		return FALSE;
	if (g_cancellable_set_error_if_cancelled (lrg_editor_job_get_cancellable (film->job), &error))
	{
		end_gpu_film (editor, film, error);
		return FALSE;
	}
	if (lrg_cinematic_renderer_step (film->film, &error))
		return TRUE;
	end_gpu_film (editor, film, error);
	return FALSE;
}

void
editor_render_abort (LrgEditor *editor)
{
	Film *film = g_object_get_data (G_OBJECT (editor), FILM_KEY);

	if (film == NULL)
		return;
	lrg_editor_job_cancel (film->job);
	editor_render_pump (editor);
}

static LrgEditorJob *
start_film (LrgEditorServer  *server,
            JsonObject       *params,
            GError          **error)
{
	static const gchar *const  exts[] = { ".mp4", ".webm", ".mov", ".gif", NULL };
	LrgEditor                 *editor = lrg_editor_server_get_editor (server);
	Film                      *film = g_new0 (Film, 1);
	LrgEditorJob              *job;
	const gchar               *output;
	const gchar               *look;
	const gchar               *dot;
	g_autofree gchar          *sequence = NULL;
	g_autofree gchar          *base_dir = NULL;
	g_autofree gchar          *name = NULL;
	g_autofree gchar          *label = NULL;
	g_autoptr(LrgFrameRenderer) pictures = NULL;
	g_autoptr(GError)          local = NULL;
	gint                       width = 1280, height = 720, motion = 1, lens = 1, paths = 0, supersampling = 1;
	gint                       preset = 0;
	gdouble                    fps = 0.0, from = 0.0, to = 0.0, letterbox = 0.0;
	gboolean                   safe_areas = FALSE, post = FALSE;

	if (!sp_in_file (server, params, "sequence", TRUE, &sequence, error) ||
	    !sp_str (params, "output", TRUE, &output, error) || !read_size (params, &width, &height, error) ||
	    !sp_num (params, "fps", 0.0, 1000.0, &fps, error) || !sp_num (params, "from", 0.0, 1e6, &from, error) ||
	    !sp_num (params, "to", 0.0, 1e6, &to, error) || !sp_int (params, "motion_samples", 1, 256, &motion, error) ||
	    !sp_int (params, "lens_samples", 1, 256, &lens, error) ||
	    !sp_int (params, "path_traced", 0, 65536, &paths, error) ||
	    !sp_int (params, "supersampling", 1, 4, &supersampling, error) ||
	    !sp_num (params, "letterbox", 0.0, 16.0, &letterbox, error) ||
	    !sp_bool (params, "safe_areas", &safe_areas, error) || !sp_bool (params, "post", &post, error) ||
	    !sp_bool (params, "resume", &film->resume, error) || !sp_str (params, "look", FALSE, &look, error) ||
	    !sp_enum (params, "look", LRG_TYPE_PHOTO_PRESET, &preset, error))
		goto fail;

	/* a name without an extension is a directory of images */
	name = g_path_get_basename (output);
	dot = strrchr (name, '.');
	if (dot == NULL || dot == name)
	{
		film->directory = TRUE;
		film->output = sp_resolve (server, output);
		if (g_file_test (film->output, G_FILE_TEST_EXISTS) && !g_file_test (film->output, G_FILE_TEST_IS_DIR))
		{
			sp_bad (error, "output", "a directory, or a .mp4, .webm, .mov or .gif file");
			goto fail;
		}
	}
	else if (!sp_out_file (server, params, "output", TRUE, exts, &film->output, error))
		goto fail;
	if (film->resume && (!film->directory || paths == 0))
	{
		sp_bad (error, "resume", "used with 'path_traced' and a directory of images");
		goto fail;
	}
	if (!film->directory && !g_str_has_suffix (output, ".gif") && !lrg_reel_video_exporter_is_ffmpeg_available ())
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
		                     "Video needs the ffmpeg program: install it, or write a .gif or a directory of images");
		goto fail;
	}
	if (paths == 0 && !IsWindowReady ())
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
		                     "This editor has no window to draw with: give 'path_traced' (paths per pixel)");
		goto fail;
	}

	film->sequence = lrg_sequence_new_from_file (sequence, &local);
	if (film->sequence == NULL)
	{
		sp_fail (error, local);
		goto fail;
	}
	film->world = make_world (server, params, &film->level, &base_dir, error);
	if (film->world == NULL)
		goto fail;
	if (paths > 0)
	{
		LrgPathTracerFrameRenderer *traced = lrg_path_tracer_frame_renderer_new (NULL);

		g_object_set (lrg_path_tracer_frame_renderer_get_settings (traced), "samples", (guint) paths, NULL);
		lrg_path_tracer_set_base_dir (lrg_path_tracer_frame_renderer_get_tracer (traced), base_dir);
		pictures = LRG_FRAME_RENDERER (traced);
	}
	else
	{
		LrgWorld3DFrameRenderer *drawn;

		film->renderer = lrg_world3d_renderer_new ();
		lrg_world3d_renderer_set_base_dir (film->renderer, base_dir);
		if (g_object_get_data (G_OBJECT (editor), EDITOR_NO_RAYS_KEY) != NULL)
		{
			LrgEnvironment              *env = lrg_world3d_get_environment (film->world);
			LrgRenderQuality            *asked = env != NULL ? lrg_environment_get_render_quality (env) : NULL;
			g_autoptr(LrgRenderQuality)  quality = asked != NULL ? lrg_render_quality_copy (asked) : NULL;

			if (quality != NULL)
			{
				g_object_set (quality, "ray-tracing", FALSE, NULL);
				lrg_world3d_renderer_set_quality (film->renderer, quality);
			}
		}
		if (post)
			lrg_world3d_renderer_set_flags (film->renderer, lrg_world3d_renderer_get_flags (film->renderer) |
			                                                LRG_WORLD3D_RENDER_FLAG_POST);
		drawn = lrg_world3d_frame_renderer_new (film->renderer);
		lrg_world3d_frame_renderer_set_supersampling (drawn, (guint) supersampling);
		lrg_world3d_frame_renderer_set_dof (drawn, lens > 1 ? LRG_FRAME_DOF_LENS : LRG_FRAME_DOF_POST);
		pictures = LRG_FRAME_RENDERER (drawn);
	}
	film->film = lrg_cinematic_renderer_new (film->world, film->sequence, pictures);
	lrg_cinematic_renderer_set_size (film->film, width, height);
	lrg_cinematic_renderer_set_fps (film->film, fps);
	lrg_cinematic_renderer_set_range (film->film, from, to);
	lrg_cinematic_renderer_set_samples (film->film, (guint) motion, (guint) lens);
	g_object_set (film->film, "letterbox", (gfloat) letterbox, "safe-areas", safe_areas, "asset-dir", base_dir, NULL);
	if (look != NULL)
	{
		g_autoptr(LrgPhotoLook) grade = lrg_photo_look_new_for_preset ((LrgPhotoPreset) preset);

		lrg_cinematic_renderer_set_look (film->film, grade);
	}
	label = g_strdup_printf ("Film %s", name);

	if (paths > 0)
	{
		job = lrg_editor_job_start (editor, "render.sequence", label, film_run, film, film_free, &local);
		return job != NULL ? job : sp_fail (error, local);
	}

	/* on the GPU: started here, drawn by the application's frames */
	film->exporter = make_exporter (film->output, film->directory, &local);
	if (film->exporter == NULL)
	{
		sp_fail (error, local);
		goto fail;
	}
	if (LRG_IS_REEL_VIDEO_EXPORTER (film->exporter))
	{
		g_autoptr(LrgWaveData) sound = lrg_cinematic_renderer_mix_audio (film->film, 48000, 2, &local);

		if (local != NULL)
		{
			sp_fail (error, local);
			goto fail;
		}
		if (sound != NULL)
			lrg_reel_video_exporter_set_audio (LRG_REEL_VIDEO_EXPORTER (film->exporter), sound);
	}
	if (!lrg_cinematic_renderer_begin (film->film, film->exporter, &local))
	{
		sp_fail (error, local);
		goto fail;
	}
	job = lrg_editor_job_begin (editor, "render.sequence", label, &local);
	if (job == NULL)
	{
		lrg_cinematic_renderer_finish (film->film, NULL);
		sp_fail (error, local);
		goto fail;
	}
	film->job = job;
	film->started = g_get_monotonic_time ();
	g_signal_connect (film->film, "progress", G_CALLBACK (on_film_progress), film);
	g_signal_connect (film->film, "frame-rendered", G_CALLBACK (on_film_frame), film);
	g_object_set_data_full (G_OBJECT (editor), FILM_KEY, film, film_free);
	return job;

fail:
	film_free (film);
	return NULL;
}

LrgEditorJob *
editor_render_start (LrgEditorServer  *server,
                     gboolean          sequence,
                     JsonObject       *params,
                     GError          **error)
{
	LrgEditorJob *running = lrg_editor_job_find_running (lrg_editor_server_get_editor (server), "render.");

	/* each takes the whole machine */
	if (running != NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
		             "Job %u (%s) is rendering: wait for it or cancel it", lrg_editor_job_get_id (running),
		             lrg_editor_job_get_label (running));
		return NULL;
	}
	return sequence ? start_film (server, params, error) : start_still (server, params, error);
}

/* ==========================================================================
 * Methods
 * ========================================================================== */

static JsonNode *
m_still (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	LrgEditorJob *job = editor_render_start (server, FALSE, params, error);

	return job != NULL ? editor_job_reply (job, NULL, error) : NULL;
}

static JsonNode *
m_sequence (LrgEditorServer  *server,
            JsonObject       *params,
            gpointer          user_data,
            GError          **error)
{
	LrgEditorJob *job = editor_render_start (server, TRUE, params, error);

	return job != NULL ? editor_job_reply (job, NULL, error) : NULL;
}

void
editor_server_register_render (LrgEditorServer *self)
{
	lrg_editor_server_register_method (self, "render.still", m_still, NULL, NULL);
	lrg_editor_server_register_method (self, "render.sequence", m_sequence, NULL, NULL);
}
