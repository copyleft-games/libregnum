/* lrg-editor-air-panel.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorAirPanel.
 *
 * What the panel knows of the level comes from the look at it
 * (lrg-editor-server-air.c): a world made from a copy, looked at again when the
 * level has been still for a moment.  While the level plays everything comes
 * from the world that plays.  Changes go through lrg-editor-air.c, which the
 * air.* methods use too, so a click and a script do the same.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#define LRG_EDITOR_PANEL_INTERNAL
#include "lrg-editor-air-panel.h"
#include "lrg-editor-app-private.h"
#include "lrg-editor-console-panel.h"
#include "lrg-editor-bench-panel.h"
#include "../lrg-editor-air-private.h"
#include "../lrg-editor-blast-private.h"
#include "../lrg-editor-air-look-private.h"
#include "../lrg-editor-server-params-private.h"
#include "../lrg-editor-server-private.h"
#include "../../air/lrg-air-component.h"
#include "../../air/lrg-air-grid-private.h"
#include "../../ui/lrg-combo-box.h"
#include "../../ui/lrg-custom-widget.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-label.h"
#include "../../ui/lrg-progress-bar.h"
#include "../../ui/lrg-property-source.h"
#include "../../ui/lrg-scroll-box.h"
#include "../../ui/lrg-spin-box.h"
#include "../../ui/lrg-text-input.h"
#include "../../ui/lrg-ui-event.h"
#include "../../ui/lrg-vbox.h"
#include "../../world3d/components/lrg-camera-component.h"

#define PANEL_KEY  "lrg-editor-air-panel"
#define N_PAGES    7
#define ROW_H      (20.0f)
#define HANDLE_R   (6.0f)
#define STILL_FOR  (600000)      /* us without a change before the level is looked at again */
#define PATIENCE   (1.5)         /* s: a level that takes longer to read is only looked at when asked */

static const gchar *const page_names[N_PAGES] = { "level", "rooms", "materials", "sounds", "slice", "bake", "check" };
static const gchar *const page_labels[N_PAGES] = { "Level", "Rooms", "Materials", "Sounds", "Slice", "Bake", "Check" };

/* A line of a list. */
typedef struct
{
	gchar   *text;
	gchar   *value;              /* at the right */
	gchar    guid[64];           /* "" for nothing to select */
	gfloat   bar;                /* 0 .. 1 behind it, < 0 for none */
	GrlColor dot;
	guint    n_lines;            /* of a text that is broken into lines */
} Row;

typedef struct
{
	LrgWidget *widget;
	GArray    *rows;
	gchar     *empty;            /* what it says without rows */
	gboolean   wraps;
	gint       selected;
} List;

/* A text in the viewport.  They are painted over the picture, for a text in the 3D
 * pass would be as small as what it is about. */
typedef struct
{
	gfloat   at[3];
	GrlColor color;
	gchar   *text;
} Label;

struct _LrgEditorAirPanel
{
	LrgContainer         parent_instance;

	LrgEditorApp        *app;            /* weak */
	LrgWorld3DRenderer  *runtime;        /* weak */
	gulong               overlay_id;
	LrgDebugDraw        *draw;
	GArray              *labels;         /* Label: the texts of the last drawing */

	LrgEditorAirPage     page;
	LrgEditorAirOverlay  overlay;
	guint                filled;         /* the look the lists were made from */
	gint64               filled_at;      /* us, while the level plays */
	gboolean             syncing;        /* the panel sets its own widgets */
	gboolean             asked;          /* for a look, however long the level takes to read */
	gboolean             then_bake;      /* when it is there */
	EditorAirFound      *breathing;      /* the look the level is given air from, NULL for none */
	guint                drawn_of;       /* the change of the level the last look was about */
	guint                parts_of;       /* the change of the level @has_parts is about */
	gboolean             has_parts;      /* something of the air to draw */

	LrgAirQuantity       quantity;
	LrgAirSpecies        species;
	guint                axis;
	gfloat               at;
	gboolean             arrows;
	gboolean             hold;           /* the colours stay what they mean */
	gfloat               low;
	gfloat               high;
	LrgAirSlice         *slice;          /* the last that was drawn, for the legend */

	/* handles */
	gint                 hot;
	gint                 drag;           /* -1: none */
	EditorAirHandle      held;
	gchar               *drag_guid;
	guint                drag_of;        /* the change of the level it began at */
	gdouble              pulled;         /* what it is set to */
	GValue               before;
	gboolean             had_before;

	/* widgets */
	LrgWidget           *top;
	LrgWidget           *header;
	LrgWidget           *working;        /* that it looks at the level */
	LrgWidget           *page_chips[N_PAGES];
	LrgWidget           *scroll;
	LrgWidget           *pages[N_PAGES];
	LrgWidget           *summary;
	LrgComboBox         *quality;
	LrgSpinBox          *budget;
	LrgWidget           *level_row;
	List                 costs;
	LrgWidget           *overlay_chips[6];
	List                 rooms;
	List                 openings;
	List                 things;
	LrgComboBox         *material;
	LrgWidget           *spectrum;
	List                 sounds;
	LrgComboBox         *quantity_box;
	LrgComboBox         *species_box;
	LrgComboBox         *axis_box;
	LrgSpinBox          *at_box;
	LrgWidget           *arrows_chip;
	LrgWidget           *hold_chip;
	LrgWidget           *legend;
	LrgWidget           *slice_hint;
	LrgComboBox         *bake_cells;
	LrgSpinBox          *bake_seconds;
	LrgTextInput        *bake_output;
	LrgWidget           *bake_chip;
	LrgProgressBar      *bake_bar;
	LrgWidget           *bake_status;
	List                 findings;
};

G_DEFINE_FINAL_TYPE (LrgEditorAirPanel, lrg_editor_air_panel, LRG_TYPE_CONTAINER)

GType
lrg_editor_air_page_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_EDITOR_AIR_PAGE_LEVEL, "LRG_EDITOR_AIR_PAGE_LEVEL", "level" },
			{ LRG_EDITOR_AIR_PAGE_ROOMS, "LRG_EDITOR_AIR_PAGE_ROOMS", "rooms" },
			{ LRG_EDITOR_AIR_PAGE_MATERIALS, "LRG_EDITOR_AIR_PAGE_MATERIALS", "materials" },
			{ LRG_EDITOR_AIR_PAGE_SOUNDS, "LRG_EDITOR_AIR_PAGE_SOUNDS", "sounds" },
			{ LRG_EDITOR_AIR_PAGE_SLICE, "LRG_EDITOR_AIR_PAGE_SLICE", "slice" },
			{ LRG_EDITOR_AIR_PAGE_BAKE, "LRG_EDITOR_AIR_PAGE_BAKE", "bake" },
			{ LRG_EDITOR_AIR_PAGE_CHECK, "LRG_EDITOR_AIR_PAGE_CHECK", "check" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgEditorAirPage", values));
	}
	return (GType) type;
}

GType
lrg_editor_air_overlay_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GFlagsValue values[] = {
			{ LRG_EDITOR_AIR_OVERLAY_PARTS, "LRG_EDITOR_AIR_OVERLAY_PARTS", "parts" },
			{ LRG_EDITOR_AIR_OVERLAY_ROOMS, "LRG_EDITOR_AIR_OVERLAY_ROOMS", "rooms" },
			{ LRG_EDITOR_AIR_OVERLAY_OPENINGS, "LRG_EDITOR_AIR_OVERLAY_OPENINGS", "openings" },
			{ LRG_EDITOR_AIR_OVERLAY_WALLS, "LRG_EDITOR_AIR_OVERLAY_WALLS", "walls" },
			{ LRG_EDITOR_AIR_OVERLAY_WAYS, "LRG_EDITOR_AIR_OVERLAY_WAYS", "ways" },
			{ LRG_EDITOR_AIR_OVERLAY_SLICE, "LRG_EDITOR_AIR_OVERLAY_SLICE", "slice" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_flags_register_static ("LrgEditorAirOverlay", values));
	}
	return (GType) type;
}

/* ==========================================================================
 * The level
 * ========================================================================== */

static LrgEditor *
editor_of (LrgEditorAirPanel *self)
{
	return self->app != NULL ? self->app->editor : NULL;
}

static LrgWorld3D *
playing_world (LrgEditorAirPanel *self)
{
	if (self->app == NULL || self->app->play == NULL || !lrg_editor_play_session_is_playing (self->app->play))
		return NULL;
	return lrg_editor_play_session_get_world3d (self->app->play);
}

static LrgAirFlow *
playing_flow (LrgEditorAirPanel *self)
{
	LrgWorld3D          *world = playing_world (self);
	LrgAirFlowComponent *flow = world != NULL ? lrg_air_flow_component_find (world) : NULL;

	return flow != NULL ? lrg_air_flow_component_get_flow (flow) : NULL;
}

static gboolean
look_now (LrgEditorAirPanel  *self,
          GError            **error)
{
	return editor_of (self) != NULL && editor_air_look_now (editor_of (self), editor_app_base_dir (self->app), error);
}

/* The look if it is as the level is now, else NULL. */
static EditorAirFound *
fresh_look (LrgEditorAirPanel *self)
{
	EditorAirLook *look = editor_of (self) != NULL ? editor_air_look (editor_of (self)) : NULL;

	return look != NULL && editor_air_look_is_new (look) && look->found->report != NULL ? look->found : NULL;
}

static void
queue_viewports (LrgEditorAirPanel *self)
{
	guint i;

	if (self->app == NULL || self->app->viewport_split == NULL)
		return;
	for (i = 0; i < LRG_EDITOR_VIEW_MAX_VIEWPORTS; i++)
	{
		LrgEditorViewportPanel *vp = lrg_editor_viewport_split_get_panel (self->app->viewport_split, i);

		if (vp != NULL)
			lrg_editor_viewport_panel_queue_render (vp);
	}
}

typedef struct
{
	LrgNode *node;
	guint    component;
} AirPlace;

static gboolean
find_air_node (LrgNode  *node,
               gpointer  data)
{
	AirPlace  *out = data;
	GPtrArray *components = lrg_node_get_components (node);
	guint      i;

	for (i = 0; i < components->len; i++)
		if (g_strcmp0 (lrg_component_desc_get_type_name (g_ptr_array_index (components, i)), "air3d") == 0)
		{
			out->node = node;
			out->component = i;
			return FALSE;
		}
	return TRUE;
}

static AirPlace
air_of_level (LrgEditorAirPanel *self)
{
	AirPlace  place = { NULL, 0 };
	LrgLevel *level = editor_of (self) != NULL ? lrg_editor_get_level (editor_of (self)) : NULL;

	if (level != NULL && lrg_level_get_root (level) != NULL)
		lrg_node_foreach (lrg_level_get_root (level), find_air_node, &place);
	return place;
}

static LrgNode *
selected_node (LrgEditorAirPanel *self)
{
	LrgEditorSelection *selection = editor_of (self) != NULL ? lrg_editor_get_selection (editor_of (self)) : NULL;

	return selection != NULL ? lrg_editor_selection_get_primary (selection) : NULL;
}

/* ==========================================================================
 * Lists
 * ========================================================================== */

static void
row_clear (gpointer data)
{
	Row *row = data;

	g_free (row->text);
	g_free (row->value);
}

static void
list_clear (List *list)
{
	g_array_set_size (list->rows, 0);
}

static Row * G_GNUC_PRINTF (4, 5)
list_add (List        *list,
          const gchar *text,
          const gchar *guid,
          const gchar *value,
          ...)
{
	Row     row;
	va_list args;

	memset (&row, 0, sizeof row);
	row.text = g_strdup (text);
	row.bar = -1.0f;
	row.n_lines = 1;
	row.dot.r = row.dot.g = row.dot.b = 150;
	row.dot.a = 255;
	g_strlcpy (row.guid, guid != NULL ? guid : "", sizeof row.guid);
	va_start (args, value);
	row.value = g_strdup_vprintf (value, args);
	va_end (args);
	g_array_append_val (list->rows, row);
	return &g_array_index (list->rows, Row, list->rows->len - 1u);
}

/* A list that got longer or shorter needs another place. */
static void
list_filled (List  *list,
             guint  before)
{
	if (list->wraps || list->rows->len != before)
		lrg_widget_queue_layout (list->widget);
}

static List *
list_of (LrgEditorAirPanel *self,
         gpointer           widget)
{
	List  *all[] = { &self->costs, &self->rooms, &self->openings, &self->things, &self->sounds, &self->findings };
	guint  i;

	for (i = 0; i < G_N_ELEMENTS (all); i++)
		if ((gpointer) all[i]->widget == widget)
			return all[i];
	return NULL;
}

/* Breaks a text into lines no wider than @width: "\n" goes where a space was. */
static gchar *
wrap (GrlFont     *font,
      const gchar *text,
      gfloat       size,
      gfloat       width,
      guint       *out_lines)
{
	g_auto(GStrv) words = NULL;
	GString      *all = g_string_new (NULL);
	GString      *line = g_string_new (NULL);
	guint         i;

	/* each paragraph by itself */
	if (strchr (text, '\n') != NULL)
	{
		g_auto(GStrv) parts = g_strsplit (text, "\n", -1);

		*out_lines = 0;
		for (i = 0; parts[i] != NULL; i++)
		{
			guint             n;
			g_autofree gchar *one = wrap (font, parts[i], size, width, &n);

			g_string_append_printf (all, "%s%s", i > 0 ? "\n" : "", one);
			*out_lines += n;
		}
		g_string_free (line, TRUE);
		return g_string_free (all, FALSE);
	}
	words = g_strsplit (text, " ", -1);
	*out_lines = 1;
	for (i = 0; words[i] != NULL; i++)
	{
		const gsize before = line->len;
		gfloat      w = 0.0f;
		gfloat      h = 0.0f;

		g_string_append_printf (line, "%s%s", before > 0 ? " " : "", words[i]);
		lrg_paint_measure_text (font, line->str, size, 0.0f, &w, &h);
		if (w <= width || before == 0)
			continue;
		g_string_truncate (line, before);
		g_string_append (all, line->str);
		g_string_append_c (all, '\n');
		g_string_assign (line, words[i]);
		(*out_lines)++;
	}
	g_string_append (all, line->str);
	g_string_free (line, TRUE);
	return g_string_free (all, FALSE);
}

static gfloat
line_height (LrgWidget *widget)
{
	return lrg_theme_get_metric (lrg_widget_get_theme (widget), LRG_THEME_METRIC_FONT_SIZE_SMALL) + 4.0f;
}

#define NOTE_KEY "air-note"

static void
note_set (LrgWidget   *widget,
          const gchar *text)
{
	if (g_strcmp0 (g_object_get_data (G_OBJECT (widget), NOTE_KEY), text) == 0)
		return;
	g_object_set_data_full (G_OBJECT (widget), NOTE_KEY, g_strdup (text), g_free);
	lrg_widget_queue_layout (widget);
}

static void
note_measure (LrgCustomWidget     *widget,
              gfloat               avail_width,
              gfloat               avail_height,
              LrgCustomWidgetSize *size,
              gpointer             user_data)
{
	LrgTheme    *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	const gchar *text = g_object_get_data (G_OBJECT (widget), NOTE_KEY);
	guint        n = 1;

	if (text != NULL && lrg_widget_get_width (LRG_WIDGET (widget)) > 60.0f)
		g_free (wrap (lrg_theme_get_ui_font (theme), text, lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL),
		              lrg_widget_get_width (LRG_WIDGET (widget)) - 4.0f, &n));
	size->width = 160.0f;
	size->height = 0.0f;
	if (text != NULL && *text != '\0')
		size->height = (gfloat) n * line_height (LRG_WIDGET (widget)) + 2.0f;
}

static void
note_paint (LrgCustomWidget *widget,
            LrgPaintList    *list,
            gfloat           x,
            gfloat           y,
            gfloat           width,
            gfloat           height,
            gpointer         user_data)
{
	LrgTheme         *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	const gfloat      fs = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL);
	const gchar      *text = g_object_get_data (G_OBJECT (widget), NOTE_KEY);
	g_autofree gchar *broken = NULL;
	g_auto(GStrv)     lines = NULL;
	guint             n;
	guint             i;

	broken = wrap (lrg_theme_get_ui_font (theme), text != NULL ? text : "", fs, width - 4.0f, &n);
	lines = g_strsplit (broken, "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
		lrg_paint_list_text (list, lrg_theme_get_ui_font (theme), lines[i], x + 2.0f,
		                     roundf (y + 1.0f + (gfloat) i * line_height (LRG_WIDGET (widget))), fs, 0.0f,
		                     lrg_theme_get_color (theme, g_object_get_data (G_OBJECT (widget), NOTE_KEY "-warns") != NULL
		                                             ? LRG_THEME_COLOR_WARNING : LRG_THEME_COLOR_TEXT_MUTED));
}

static gfloat
row_height (List *list,
            guint i)
{
	const Row *row = &g_array_index (list->rows, Row, i);

	return list->wraps ? (gfloat) row->n_lines * line_height (list->widget) + 10.0f : ROW_H;
}

static void
list_measure (LrgCustomWidget     *widget,
              gfloat               avail_width,
              gfloat               avail_height,
              LrgCustomWidgetSize *size,
              gpointer             user_data)
{
	List        *list = list_of (LRG_EDITOR_AIR_PANEL (user_data), widget);
	LrgTheme    *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	const gfloat width = lrg_widget_get_width (LRG_WIDGET (widget));
	guint        i;

	size->width = 160.0f;
	size->height = 2.0f;
	if (list == NULL)
		return;
	for (i = 0; i < list->rows->len; i++)
	{
		if (list->wraps && width > 60.0f)
			g_free (wrap (lrg_theme_get_ui_font (theme), g_array_index (list->rows, Row, i).text,
			              lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL), width - 30.0f,
			              &g_array_index (list->rows, Row, i).n_lines));
		size->height += row_height (list, i);
	}
	if (list->rows->len == 0)
		size->height += ROW_H;
}

static void
list_paint (LrgCustomWidget *widget,
            LrgPaintList    *out,
            gfloat           x,
            gfloat           y,
            gfloat           width,
            gfloat           height,
            gpointer         user_data)
{
	LrgEditorAirPanel *self = LRG_EDITOR_AIR_PANEL (user_data);
	List              *list = list_of (self, widget);
	LrgTheme          *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	LrgNode           *node = selected_node (self);
	const gchar       *guid = node != NULL ? lrg_node_get_guid (node) : NULL;
	const gfloat       fs = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL);
	const gfloat       radius = lrg_theme_get_metric (theme, LRG_THEME_METRIC_CORNER_RADIUS);
	GrlFont           *font = lrg_theme_get_ui_font (theme);
	const GrlColor    *text = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT);
	const GrlColor    *muted = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT_MUTED);
	GrlColor           track = *lrg_theme_get_color (theme, LRG_THEME_COLOR_TRACK);
	gfloat             ry = y + 1.0f;
	guint              i;

	if (list == NULL)
		return;
	track.a = (guint8) (track.a / 2);
	lrg_paint_list_rect (out, x, y, width, height, radius, &track);
	if (list->rows->len == 0)
	{
		lrg_paint_list_push_clip (out, x, y, width, height);
		lrg_paint_list_text (out, font, list->empty != NULL ? list->empty : "", x + 10.0f, roundf (y + (ROW_H - fs) * 0.5f), fs, 0.0f,
		                     muted);
		lrg_paint_list_pop_clip (out);
		return;
	}
	for (i = 0; i < list->rows->len; i++)
	{
		const Row   *row = &g_array_index (list->rows, Row, i);
		const gfloat h = row_height (list, i);
		gfloat       vw = 0.0f;
		gfloat       vh = 0.0f;

		if ((*row->guid != '\0' && g_strcmp0 (row->guid, guid) == 0) || list->selected == (gint) i)
			lrg_paint_list_rect (out, x + 2.0f, ry, width - 4.0f, h - 1.0f, radius, lrg_theme_get_color (theme, LRG_THEME_COLOR_SELECTION));
		if (row->bar >= 0.0f)
		{
			GrlColor fill = *lrg_theme_get_color (theme, row->bar > 1.0f ? LRG_THEME_COLOR_WARNING : LRG_THEME_COLOR_ACCENT);

			fill.a = 90;
			lrg_paint_list_rect (out, x + 2.0f, ry + 1.0f, (width - 4.0f) * MIN (row->bar, 1.0f), h - 3.0f, radius, &fill);
		}
		lrg_paint_list_circle (out, x + 11.0f, ry + (list->wraps ? 5.0f + 0.5f * line_height (list->widget) : 0.5f * h), 3.5f, &row->dot);
		if (list->wraps)
		{
			guint             n;
			g_autofree gchar *broken = wrap (font, row->text, fs, width - 30.0f, &n);
			g_auto(GStrv)     lines = g_strsplit (broken, "\n", -1);
			guint             l;

			for (l = 0; lines[l] != NULL; l++)
				lrg_paint_list_text (out, font, lines[l], x + 22.0f, roundf (ry + 5.0f + (gfloat) l * line_height (list->widget)), fs, 0.0f, text);
		}
		else
		{
			lrg_paint_measure_text (font, row->value, fs, 0.0f, &vw, &vh);
			vw = MIN (vw, 0.75f * width);
			lrg_paint_list_push_clip (out, x + 22.0f, ry, MAX (width - 36.0f - vw, 0.0f), h);
			lrg_paint_list_text (out, font, row->text, x + 22.0f, roundf (ry + (h - fs) * 0.5f - 1.0f), fs, 0.0f, text);
			lrg_paint_list_pop_clip (out);
			lrg_paint_list_push_clip (out, x + width - 8.0f - vw, ry, vw + 2.0f, h);
			lrg_paint_list_text (out, font, row->value, x + width - 8.0f - vw, roundf (ry + (h - fs) * 0.5f - 1.0f), fs, 0.0f, muted);
			lrg_paint_list_pop_clip (out);
		}
		ry += h;
	}
}

static gboolean
list_event (LrgCustomWidget  *widget,
            const LrgUIEvent *event,
            gpointer          user_data)
{
	LrgEditorAirPanel *self = LRG_EDITOR_AIR_PANEL (user_data);
	List              *list = list_of (self, widget);
	gfloat             y = lrg_widget_get_world_y (LRG_WIDGET (widget)) + 1.0f;
	guint              i;

	if (list == NULL || lrg_ui_event_get_event_type (event) != LRG_UI_EVENT_MOUSE_BUTTON_DOWN || lrg_ui_event_get_button (event) != 0)
		return FALSE;
	for (i = 0; i < list->rows->len; i++)
	{
		const Row *row = &g_array_index (list->rows, Row, i);

		y += row_height (list, i);
		if (lrg_ui_event_get_y (event) >= y)
			continue;
		if (*row->guid != '\0' && editor_of (self) != NULL)
		{
			LrgNode *node = lrg_editor_find_node (editor_of (self), row->guid);

			if (node != NULL)
				lrg_editor_select (editor_of (self), node, FALSE);
		}
		else if (list == &self->rooms)
		{
			list->selected = list->selected == (gint) i ? -1 : (gint) i;
			queue_viewports (self);
		}
		return TRUE;
	}
	return FALSE;
}

/* ==========================================================================
 * Filling the pages
 * ========================================================================== */

static GrlColor
rgb (guint8 r,
     guint8 g,
     guint8 b)
{
	GrlColor c;

	c.r = r;
	c.g = g;
	c.b = b;
	c.a = 255;
	return c;
}

static LrgAirSnapshot *
ref_snapshot (LrgEditorAirPanel *self)
{
	LrgAirFlow     *flow = playing_flow (self);
	EditorAirFound *look;

	if (flow != NULL && lrg_air_flow_get_grid (flow) != NULL)
		return lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (flow));
	look = fresh_look (self);
	return look != NULL ? lrg_air_report_ref_snapshot (look->report) : NULL;
}

static void
fill_rooms (LrgEditorAirPanel *self)
{
	const guint n_rooms = self->rooms.rows->len;
	const guint n_openings = self->openings.rows->len;
	g_autoptr(LrgAirSnapshot) snap = ref_snapshot (self);
	LrgAirFlow               *flow = playing_flow (self);
	guint                     i;

	list_clear (&self->rooms);
	list_clear (&self->openings);
	for (i = 0; snap != NULL && i < lrg_air_snapshot_get_n_rooms (snap); i++)
	{
		const LrgAirRoom *room = lrg_air_snapshot_get_room (snap, i);
		g_autofree gchar *name = room->outside ? g_strdup ("Outside") : g_strdup_printf ("Room %u", room->id);
		LrgAirSample      air;
		LrgAirSample      out;
		Row              *row;

		if (flow != NULL && !room->outside && lrg_air_gas_get_room (lrg_air_flow_get_gas (flow), room->id, &air))
		{
			lrg_air_gas_get_outside (lrg_air_flow_get_gas (flow), &out);
			/* against the outside at its own height */
			row = list_add (&self->rooms, name, NULL, "%.0f m\302\263   %+.1f Pa   %.1f \302\260C", (gdouble) room->volume,
			                air.pressure - out.pressure + (gdouble) out.density * 9.81 * room->center[1], (gdouble) air.temperature - 273.15);
		}
		else if (room->outside)
			row = list_add (&self->rooms, name, NULL, "%.0f m\302\263 in the box", (gdouble) room->volume);
		else
			row = list_add (&self->rooms, name, NULL, "%.1f m\302\263   %.0f m\302\262   rings %.2g s", (gdouble) room->volume,
			                (gdouble) room->surface, (gdouble) lrg_air_room_get_reverberation (room, 4));
		row->dot = room->outside ? rgb (120, 140, 160) : rgb (110, 230, 230);
		/* and what it is made of at each height, where the level has layers */
		if (flow != NULL && lrg_air_flow_get_layers (flow) != NULL && !room->outside)
		{
			LrgAirLayers *layers = lrg_air_flow_get_layers (flow);
			guint         k;

			for (k = lrg_air_layers_get_n_layers (layers, room->id); k > 0; k--)
			{
				g_autofree gchar *height = NULL;
				gdouble           low;
				gdouble           high;
				gdouble           most = 0.0;
				guint             which = 0;
				guint             s;

				if (!lrg_air_layers_get_layer (layers, room->id, k - 1u, &air, &low, &high, NULL))
					continue;
				/* the gas with the most of it that is not ordinary air */
				for (s = 0; s < LRG_AIR_N_SPECIES; s++)
					if (s != LRG_AIR_NITROGEN && s != LRG_AIR_OXYGEN && s != LRG_AIR_WATER_VAPOUR
					    && (gdouble) air.content[s] > most)
					{
						most = air.content[s];
						which = s;
					}
				height = g_strdup_printf ("  %.1f to %.1f m", low, high);
				if (most > 1e-6)
				{
					g_autoptr(GEnumClass) kinds = g_type_class_ref (LRG_TYPE_AIR_SPECIES);
					const GEnumValue     *kind = g_enum_get_value (kinds, (gint) which);

					row = list_add (&self->rooms, height, NULL, "%.1f \302\260C   %.4f kg/m\302\263   %s %.3g g/m\302\263",
					                (gdouble) air.temperature - 273.15, (gdouble) air.density,
					                kind != NULL ? kind->value_nick : "gas", 1000.0 * most);
				}
				else
					row = list_add (&self->rooms, height, NULL, "%.1f \302\260C   %.4f kg/m\302\263",
					                (gdouble) air.temperature - 273.15, (gdouble) air.density);
				row->dot = rgb (90, 170, 200);
			}
		}
	}
	for (i = 0; snap != NULL && i < lrg_air_snapshot_get_n_openings (snap); i++)
	{
		const LrgAirOpening *o = lrg_air_snapshot_get_opening (snap, i);
		const LrgAirRoom    *a = lrg_air_snapshot_find_room (snap, o->room_a);
		const LrgAirRoom    *b = lrg_air_snapshot_find_room (snap, o->room_b);
		g_autofree gchar    *from = a != NULL && !a->outside ? g_strdup_printf ("Room %u", a->id) : g_strdup ("Outside");
		g_autofree gchar    *to = b != NULL && !b->outside ? g_strdup_printf ("Room %u", b->id) : g_strdup ("Outside");
		g_autofree gchar    *name = g_strdup_printf ("%s to %s", from, to);
		gdouble              ab;
		gdouble              ba;
		Row                 *row;

		if (flow != NULL && lrg_air_gas_get_flow (lrg_air_flow_get_gas (flow), i, &ab, &ba))
			row = list_add (&self->openings, name, NULL, "%.2f m\302\262   %.3g kg/s there, %.3g back", (gdouble) o->area, ab, ba);
		else
			row = list_add (&self->openings, name, NULL, "%.2f m\302\262", (gdouble) o->area);
		row->dot = rgb (80, 220, 255);
	}
	list_filled (&self->rooms, n_rooms);
	list_filled (&self->openings, n_openings);
}

static void
fill_things (LrgEditorAirPanel *self)
{
	const guint n_things = self->things.rows->len;
	static const gchar *const why[] = { "said", "by its material", "by its name", "nothing says" };
	EditorAirFound           *look = fresh_look (self);
	guint                     pass;
	guint                     i;

	list_clear (&self->things);
	/* what nobody knows comes first */
	for (pass = 0; look != NULL && pass < 2; pass++)
		for (i = 0; i < lrg_air_report_get_n_guesses (look->report); i++)
		{
			const LrgAirGuess *g = lrg_air_report_get_guess (look->report, i);
			Row               *row;

			if ((g->kind == LRG_AIR_GUESS_NOTHING) != (pass == 0))
				continue;
			row = list_add (&self->things, g->name != NULL ? g->name : "(no name)", g->guid, "%s   %s", g->material, why[g->kind]);
			row->dot = pass == 0 ? rgb (240, 170, 60) : g->kind == LRG_AIR_GUESS_SAID ? rgb (90, 200, 110) : rgb (120, 170, 230);
		}
	list_filled (&self->things, n_things);
}

/* The sounds of the last look with their ways, NULL when there is none.  They are
 * heard by the listener, else by the camera of the viewport. */
static GArray *
sounds_now (LrgEditorAirPanel *self)
{
	EditorAirFound *look = fresh_look (self);
	LrgEditorView  view;
	gfloat         ear[3] = { 0.0f, 0.0f, 0.0f };
	gfloat         ahead[3] = { 0.0f, 0.0f, -1.0f };
	gfloat         up[3] = { 0.0f, 1.0f, 0.0f };
	guint          k;

	if (look == NULL)
		return NULL;
	if (look->has_ear)
	{
		memcpy (ear, look->ear, sizeof ear);
		memcpy (ahead, look->ahead, sizeof ahead);
		memcpy (up, look->up, sizeof up);
	}
	else if (self->app->view != NULL)
	{
		lrg_editor_view_state_get_view (self->app->view, -1, &view);
		memcpy (ear, view.position, sizeof ear);
		for (k = 0; k < 3; k++)
			ahead[k] = view.target[k] - view.position[k];
	}
	return editor_air_sounds (look, ear, ahead, up);
}

/* "in front", "35\302\260 left", "behind, 20\302\260 up" */
static gchar *
side_text (const EditorAirSound *s)
{
	const gfloat      off = fabsf (s->right);
	g_autofree gchar *around = NULL;

	if (fabsf (s->above) >= 75.0f)
		return g_strdup (s->above > 0.0f ? "overhead" : "below");
	if (off < 5.0f)
		around = g_strdup ("in front");
	else if (off > 175.0f)
		around = g_strdup ("behind");
	else
		around = g_strdup_printf ("%.0f\302\260 %s", (gdouble) off, s->right > 0.0f ? "right" : "left");
	if (fabsf (s->above) < 5.0f)
		return g_steal_pointer (&around);
	return g_strdup_printf ("%s, %.0f\302\260 %s", around, (gdouble) fabsf (s->above), s->above > 0.0f ? "up" : "down");
}

static void
fill_sounds (LrgEditorAirPanel *self)
{
	const guint       n_sounds = self->sounds.rows->len;
	g_autoptr(GArray) all = sounds_now (self);
	guint             i;

	list_clear (&self->sounds);
	for (i = 0; all != NULL && i < all->len; i++)
	{
		const EditorAirSound *s = &g_array_index (all, EditorAirSound, i);
		g_autofree gchar     *side = side_text (s);
		Row                  *row;

		if (!s->in_air)
			row = list_add (&self->sounds, s->name, s->guid, "not through the air");
		else if (!s->found)
			row = list_add (&self->sounds, s->name, s->guid, "only through walls");
		else
			row = list_add (&self->sounds, s->name, s->guid, "%s   %.1f m   %s   -%.0f dB, -%.0f", side, (gdouble) s->path.length,
			                s->path.in_sight ? "in sight" : s->path.n_bends == 1 ? "1 corner" : s->path.n_bends == 2 ? "2 corners" : "3+ corners",
			                20.0 * log10 (MAX (s->path.length, 0.1f)) + (gdouble) s->path.loss[3],
			                20.0 * log10 (MAX (s->path.length, 0.1f)) + (gdouble) s->path.loss[6]);
		row->dot = !s->in_air ? rgb (150, 150, 150) : !s->found ? rgb (240, 170, 60) : s->path.in_sight ? rgb (90, 200, 110) : rgb (120, 170, 230);
	}
	list_filled (&self->sounds, n_sounds);
}

static void
fill_findings (LrgEditorAirPanel *self)
{
	const guint n_findings = self->findings.rows->len;
	EditorAirFound *look = fresh_look (self);
	guint          i;

	list_clear (&self->findings);
	for (i = 0; look != NULL && i < lrg_air_report_get_n_findings (look->report); i++)
	{
		const LrgAirFinding *f = lrg_air_report_get_finding (look->report, i);
		Row                 *row = list_add (&self->findings, f->text, f->guid, "%s", "");

		row->dot = f->serious ? rgb (235, 90, 80) : rgb (240, 170, 60);
	}
	list_filled (&self->findings, n_findings);
}

static void
fill_costs (LrgEditorAirPanel *self)
{
	const guint n_costs = self->costs.rows->len;
	LrgWorld3D      *world = playing_world (self);
	LrgAirComponent *air = world != NULL ? lrg_air_component_find (world) : NULL;
	static const gchar *const names[] = { "Cells", "Rooms, wind and bodies", "Smoke", "Sound" };
	gdouble          ms[4];
	gdouble          all;
	gfloat           budget = 0.0f;
	guint            i;

	list_clear (&self->costs);
	if (air == NULL)
	{
		list_filled (&self->costs, n_costs);
		return;
	}
	all = lrg_air_component_get_cost (air, &ms[0], &ms[1], &ms[2], &ms[3]);
	g_object_get (air, "budget", &budget, NULL);
	for (i = 0; i < 4; i++)
		list_add (&self->costs, names[i], NULL, "%.2f ms", ms[i])->bar = budget > 0.0f ? (gfloat) ms[i] / budget : 0.0f;
	list_add (&self->costs, "Together", NULL, "%.2f of %.3g ms%s", all, (gdouble) budget,
	          lrg_air_component_get_thrift (air) > 0 ? ", saving" : "")->bar = budget > 0.0f ? (gfloat) all / budget : 0.0f;
	if (lrg_air_component_get_sound_component (air) != NULL)
	{
		LrgAirSound *sound = lrg_air_sound_component_get_sound (lrg_air_component_get_sound_component (air));
		gdouble      mean;
		gdouble      worst;

		lrg_air_sound_get_load (sound, &mean, &worst);
		/* 256 samples at 48 kHz are 5333 us */
		list_add (&self->costs, "Sound thread", NULL, "%.0f us a block, %u sounds", mean, lrg_air_sound_get_n_playing (sound))->bar =
			(gfloat) (mean / 5333.0);
	}
	if (lrg_air_component_get_flow_component (air) != NULL
	    && lrg_air_flow_component_get_smoke (lrg_air_component_get_flow_component (air)) != NULL)
	{
		LrgAirSmoke *smoke = lrg_air_flow_component_get_smoke (lrg_air_component_get_flow_component (air));

		const gdouble took = lrg_air_smoke_get_time (smoke);

		/* cards without timers say less than nothing */
		if (took >= 0.0)
			list_add (&self->costs, lrg_air_smoke_get_backend (smoke) == LRG_AIR_BACKEND_GPU ? "Smoke on the card" : "Smoke on all processors",
			          NULL, "%.2f ms", took);
	}
	list_filled (&self->costs, n_costs);
}

static void
sync_level (LrgEditorAirPanel *self)
{
	AirPlace          air = air_of_level (self);
	g_autofree gchar *text = NULL;

	lrg_widget_set_visible (self->level_row, air.node != NULL);
	if (air.node == NULL)
		text = g_strdup ("This level has no air. Make it breathe: sound, wind, gas and smoke through its rooms.");
	else
	{
		LrgComponentDesc *desc = g_ptr_array_index (lrg_node_get_components (air.node), air.component);
		const GValue     *v = lrg_component_desc_get_value (desc, "quality");
		g_auto(GValue)    q = G_VALUE_INIT;
		gint              quality = 0;

		g_value_init (&q, LRG_TYPE_AIR_QUALITY);
		if (v != NULL && G_VALUE_HOLDS_ENUM (v))
			quality = g_value_get_enum (v);
		else if (v != NULL && G_VALUE_HOLDS_STRING (v) && g_value_get_string (v) != NULL
		         && lrg_property_value_from_string (&q, g_value_get_string (v)))
			quality = g_value_get_enum (&q);
		text = g_strdup_printf ("\"%s\": a box of %.4g x %.4g x %.4g m", lrg_node_get_name (air.node), editor_air_number (desc, "size-x"),
		                        editor_air_number (desc, "size-y"), editor_air_number (desc, "size-z"));
		self->syncing = TRUE;
		if (!lrg_combo_box_get_popup_open (self->quality) && lrg_combo_box_get_selected (self->quality) != quality)
			lrg_combo_box_set_selected (self->quality, quality);
		if (!lrg_spin_box_get_scrubbing (self->budget))
			lrg_spin_box_set_value (self->budget, editor_air_number (desc, "budget"));
		self->syncing = FALSE;
	}
	note_set (self->summary, text);
}

static void
sync_slice (LrgEditorAirPanel *self)
{
	self->syncing = TRUE;
	lrg_combo_box_set_selected (self->quantity_box, (gint) self->quantity);
	lrg_combo_box_set_selected (self->species_box, (gint) self->species);
	lrg_combo_box_set_selected (self->axis_box, self->axis == 1 ? 0 : self->axis == 2 ? 1 : 2);
	if (!lrg_spin_box_get_scrubbing (self->at_box))
		lrg_spin_box_set_value (self->at_box, self->at);
	self->syncing = FALSE;
	lrg_widget_set_visible (LRG_WIDGET (self->species_box), self->quantity == LRG_AIR_QUANTITY_GAS);
	editor_chip_set_checked (self->arrows_chip, self->arrows);
	editor_chip_set_checked (self->hold_chip, self->hold);
	lrg_widget_set_visible (LRG_WIDGET (self->slice_hint), playing_flow (self) == NULL);
}

static LrgEditorJob *
bake_job (LrgEditorAirPanel *self)
{
	g_autoptr(GList) jobs = editor_of (self) != NULL ? lrg_editor_job_list (editor_of (self)) : NULL;
	GList           *l;

	for (l = g_list_last (jobs); l != NULL; l = l->prev)
		if (g_strcmp0 (lrg_editor_job_get_kind (l->data), "air.bake") == 0)
			return l->data;
	return NULL;
}

static gboolean
is_baking (LrgEditorAirPanel *self)
{
	LrgEditorJob *job = bake_job (self);

	return job != NULL && lrg_editor_job_get_state (job) == LRG_EDITOR_JOB_RUNNING;
}

static void
sync_bake (LrgEditorAirPanel *self)
{
	LrgEditorJob     *job = bake_job (self);
	const gboolean    running = is_baking (self);
	const gboolean    busy = running || self->then_bake;
	g_autofree gchar *text = NULL;

	editor_chip_set_label (self->bake_chip, busy ? "Cancel" : "Bake");
	editor_chip_set_icon (self->bake_chip, busy ? LRG_ICON_STOP : LRG_ICON_PLAY);
	editor_chip_set_tint (self->bake_chip, busy ? LRG_THEME_COLOR_DANGER : LRG_THEME_COLOR_SUCCESS);
	lrg_widget_set_visible (LRG_WIDGET (self->bake_bar), running);
	if (self->then_bake)
		text = g_strdup ("Finding the rooms first");
	else if (job == NULL)
		text = g_strdup ("Works out ahead what the rooms do to sound. A bake that was stopped goes on where it was.");
	else if (running)
	{
		g_autofree gchar *stage = lrg_editor_job_dup_stage (job);
		const gdouble     done = lrg_editor_job_get_progress (job);
		const gdouble     spent = lrg_editor_job_get_elapsed (job);

		lrg_progress_bar_set_value (self->bake_bar, done);
		text = done > 0.02 ? g_strdup_printf ("%s, about %.0f s to go", stage != NULL ? stage : "", spent / done * (1.0 - done))
		                   : g_strdup (stage != NULL ? stage : "Starting");
	}
	else if (lrg_editor_job_get_state (job) == LRG_EDITOR_JOB_FAILED)
		text = g_strdup (lrg_editor_job_get_error (job));
	else if (lrg_editor_job_get_state (job) == LRG_EDITOR_JOB_CANCELLED)
		text = g_strdup ("Stopped. What is done is kept.");
	else
	{
		g_autoptr(JsonNode) result = lrg_editor_job_dup_result (job);
		JsonObject         *o = result != NULL ? json_node_get_object (result) : NULL;

		text = o == NULL ? g_strdup ("Done")
		       : g_strdup_printf ("%" G_GINT64_FORMAT " places, %.1f MB, %.0f s. Name the file in air3d, responses-path.",
		                          json_object_get_int_member (o, "places"), (gdouble) json_object_get_int_member (o, "bytes") / 1048576.0,
		                          lrg_editor_job_get_elapsed (job));
	}
	note_set (self->bake_status, text);
}

/* What a node's own surface says it is made of, as a number of the presets; the
 * list knows it only after the next look. */
static gint
own_material (LrgNode *node)
{
	const gchar *const *names = lrg_air_material_list_presets ();
	LrgComponentDesc   *surface = lrg_node_find_component (node, "air-surface3d");
	const GValue       *value = surface != NULL ? lrg_component_desc_get_value (surface, "material") : NULL;
	guint               k;

	if (value == NULL || !G_VALUE_HOLDS_STRING (value))
		return -1;
	for (k = 0; names[k] != NULL; k++)
		if (g_strcmp0 (names[k], g_value_get_string (value)) == 0)
			return (gint) k;
	return -1;
}

static void
sync_widgets (LrgEditorAirPanel *self)
{
	EditorAirLook *look;
	guint          i;

	if (self->scroll == NULL || self->app == NULL)
		return;
	look = editor_air_look (editor_of (self));
	for (i = 0; i < N_PAGES; i++)
	{
		editor_chip_set_checked (self->page_chips[i], (guint) self->page == i);
		lrg_widget_set_visible (self->pages[i], (guint) self->page == i);
	}
	for (i = 0; i < G_N_ELEMENTS (self->overlay_chips); i++)
		editor_chip_set_checked (self->overlay_chips[i], (self->overlay & (1u << i)) != 0);
	note_set (self->working, look->coming != NULL || self->breathing != NULL ? "Looking at the level ..."
	                         : !editor_air_look_is_new (look) && look->blocked > PATIENCE && playing_world (self) == NULL
	                           ? "The level has changed. It takes long to read, so it is looked at when asked: Check, Look Again" : "");
	if (playing_world (self) != NULL)
	{
		/* four times a second is as fast as anybody reads */
		if (g_get_monotonic_time () - self->filled_at < 250000)
			return;
		self->filled_at = g_get_monotonic_time ();
		self->filled = 0;
		fill_rooms (self);
		fill_costs (self);
	}
	else if (fresh_look (self) != NULL && self->filled != look->found->of)
	{
		self->filled = look->found->of;
		self->rooms.selected = -1;
		fill_rooms (self);
		fill_things (self);
		fill_findings (self);
		fill_costs (self);
		fill_sounds (self);
	}
	{
		LrgNode *node = selected_node (self);
		gint     index = -1;

		if (node != NULL)
			index = own_material (node);
		if (node != NULL && index < 0 && self->page == LRG_EDITOR_AIR_PAGE_MATERIALS)
			for (i = 0; i < self->things.rows->len; i++)
				if (g_strcmp0 (g_array_index (self->things.rows, Row, i).guid, lrg_node_get_guid (node)) == 0)
				{
					const gchar *const *names = lrg_air_material_list_presets ();
					g_auto(GStrv)       words = g_strsplit (g_array_index (self->things.rows, Row, i).value, " ", 2);
					guint               k;

					for (k = 0; names[k] != NULL; k++)
						if (strcmp (names[k], words[0]) == 0)
							index = (gint) k;
				}
		self->syncing = TRUE;
		if (!lrg_combo_box_get_popup_open (self->material) && lrg_combo_box_get_selected (self->material) != index)
			lrg_combo_box_set_selected (self->material, index);
		self->syncing = FALSE;
	}
	sync_level (self);
	sync_slice (self);
	sync_bake (self);
}

/* ==========================================================================
 * Pictures: the spectrum of a material, the legend of a slice
 * ========================================================================== */

static void
spectrum_measure (LrgCustomWidget     *widget,
                  gfloat               avail_width,
                  gfloat               avail_height,
                  LrgCustomWidgetSize *size,
                  gpointer             user_data)
{
	size->width = 160.0f;
	size->height = 96.0f;
}

static void
spectrum_paint (LrgCustomWidget *widget,
                LrgPaintList    *list,
                gfloat           x,
                gfloat           y,
                gfloat           width,
                gfloat           height,
                gpointer         user_data)
{
	static const gchar *const bands[] = { "63", "125", "250", "500", "1k", "2k", "4k", "8k" };
	LrgEditorAirPanel        *self = LRG_EDITOR_AIR_PANEL (user_data);
	LrgTheme                 *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	GrlFont                  *font = lrg_theme_get_ui_font (theme);
	const gfloat              fs = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL);
	const GrlColor           *muted = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT_MUTED);
	const gint                index = lrg_combo_box_get_selected (self->material);
	const gchar *const       *names = lrg_air_material_list_presets ();
	g_autoptr(LrgAirMaterial) material = index >= 0 ? lrg_air_material_new_preset (names[index]) : NULL;
	const gfloat              step = width / (gfloat) LRG_AIR_N_BANDS;
	guint                     b;

	lrg_paint_list_rect (list, x, y, width, height, 6.0f, lrg_theme_get_color (theme, LRG_THEME_COLOR_INPUT));
	if (material == NULL)
	{
		lrg_paint_list_text (list, font, "Select something to see what it swallows", x + 10.0f, roundf (y + 0.5f * (height - fs)), fs, 0.0f, muted);
		return;
	}
	for (b = 0; b < LRG_AIR_N_BANDS; b++)
	{
		const gfloat      a = CLAMP (lrg_air_material_get_absorption (material, b), 0.0f, 1.0f);
		const gfloat      full = height - 2.0f * fs - 14.0f;
		const gfloat      left = x + step * (gfloat) b;
		g_autofree gchar *number = g_strdup_printf (a < 0.0995f ? "%.2f" : "%.1f", (gdouble) a);
		gfloat            w = 0.0f;
		gfloat            h = 0.0f;

		lrg_paint_list_rect (list, left + 0.2f * step, y + fs + 7.0f + full * (1.0f - a), 0.6f * step, MAX (full * a, 1.0f), 2.0f,
		                     lrg_theme_get_color (theme, LRG_THEME_COLOR_ACCENT));
		lrg_paint_measure_text (font, number, fs, 0.0f, &w, &h);
		lrg_paint_list_text (list, font, number, roundf (left + 0.5f * (step - w)), roundf (y + 3.0f + full * (1.0f - a)), fs, 0.0f,
		                     lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT));
		lrg_paint_measure_text (font, bands[b], fs, 0.0f, &w, &h);
		lrg_paint_list_text (list, font, bands[b], roundf (left + 0.5f * (step - w)), roundf (y + height - fs - 4.0f), fs, 0.0f, muted);
	}
}

static void
legend_measure (LrgCustomWidget     *widget,
                gfloat               avail_width,
                gfloat               avail_height,
                LrgCustomWidgetSize *size,
                gpointer             user_data)
{
	size->width = 160.0f;
	size->height = 40.0f;
}

static void
legend_paint (LrgCustomWidget *widget,
              LrgPaintList    *list,
              gfloat           x,
              gfloat           y,
              gfloat           width,
              gfloat           height,
              gpointer         user_data)
{
	LrgEditorAirPanel *self = LRG_EDITOR_AIR_PANEL (user_data);
	LrgTheme          *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	GrlFont           *font = lrg_theme_get_ui_font (theme);
	const gfloat       fs = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL);
	const GrlColor    *text = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT);
	gfloat             low;
	gfloat             high;
	guint              i;

	if (self->slice == NULL || playing_flow (self) == NULL)
		return;
	lrg_air_slice_get_range (self->slice, &low, &high);
	for (i = 0; i < 48; i++)
	{
		gfloat   c[3];
		GrlColor color;

		lrg_air_slice_get_color (self->slice, low + ((gfloat) i + 0.5f) / 48.0f * (high - low), c);
		color = rgb ((guint8) (255.0f * c[0]), (guint8) (255.0f * c[1]), (guint8) (255.0f * c[2]));
		lrg_paint_list_rect (list, x + width * (gfloat) i / 48.0f, y, width / 48.0f + 1.0f, 16.0f, 0.0f, &color);
	}
	for (i = 0; i < 3; i++)
	{
		const gdouble     value = (gdouble) (low + 0.5f * (gfloat) i * (high - low));
		g_autofree gchar *t = g_strdup_printf (fabs (value) < 1000.0 ? "%.3g %s" : "%.0f %s", value, lrg_air_slice_get_unit (self->slice));
		gfloat            w = 0.0f;
		gfloat            h = 0.0f;

		lrg_paint_measure_text (font, t, fs, 0.0f, &w, &h);
		lrg_paint_list_text (list, font, t, roundf (x + 0.5f * (gfloat) i * (width - w)), y + 20.0f, fs, 0.0f, text);
	}
}

/* ==========================================================================
 * Into the viewports
 * ========================================================================== */

typedef struct
{
	LrgDebugDraw       *draw;
	LrgEditorSelection *selection;
	gboolean            parts;          /* FALSE: only where the level is heard from */
} Drawing;

/* Parts of the air, and how far explosives get */
static gboolean
is_drawn (LrgNode *node)
{
	return editor_air_is_part (node) || editor_blast_desc (node, NULL) != NULL;
}

/* Not by lrg_node_foreach(), which can end but not leave out what is below a node
 * that is hidden. */
static void
draw_node (LrgNode       *node,
           const Drawing *to)
{
	GPtrArray *children = lrg_node_get_children (node);
	guint      i;

	if (!lrg_node_get_visible (node))
		return;
	if ((to->parts && is_drawn (node)) || lrg_node_find_component (node, "audio-listener") != NULL)
		editor_air_draw_node (node, to->draw, to->selection != NULL && lrg_editor_selection_contains (to->selection, node));
	for (i = 0; children != NULL && i < children->len; i++)
		draw_node (g_ptr_array_index (children, i), to);
}

static gboolean
is_no_part (LrgNode  *node,
            gpointer  data)
{
	(void) data;
	return !is_drawn (node);
}

/* Whether the level has a part of the air.  Most have none, and a large one is not
 * walked through for every picture to find that out. */
static gboolean
has_parts (LrgEditorAirPanel *self)
{
	const guint changed = editor_air_look (editor_of (self))->changed;

	if (self->parts_of != changed)
	{
		self->parts_of = changed;
		self->has_parts = !lrg_node_foreach (lrg_level_get_root (lrg_editor_get_level (editor_of (self))), is_no_part, NULL);
	}
	return self->has_parts;
}

static GrlVector3
vec (const gfloat *p)
{
	GrlVector3 v;

	v.x = p[0];
	v.y = p[1];
	v.z = p[2];
	return v;
}

static void
draw_rooms (LrgEditorAirPanel *self,
            LrgDebugDraw      *draw)
{
	g_autoptr(LrgAirSnapshot) snap = ref_snapshot (self);
	guint                     i;

	for (i = 0; snap != NULL && (self->overlay & LRG_EDITOR_AIR_OVERLAY_ROOMS) && i < lrg_air_snapshot_get_n_rooms (snap); i++)
	{
		const LrgAirRoom *room = lrg_air_snapshot_get_room (snap, i);
		const gboolean    lit = self->rooms.selected == (gint) i;
		GrlColor          c = lit ? rgb (255, 230, 90) : rgb (110, 230, 230);
		GrlVector3        min = vec (room->min);
		GrlVector3        max = vec (room->max);
		GrlVector3        at = vec (room->center);
		g_autofree gchar *text = NULL;

		if (room->outside && !lit)
			continue;
		lrg_debug_draw_box (draw, &min, &max, &c, 0.0f);
		text = room->outside ? g_strdup ("outside")
		       : g_strdup_printf ("Room %u: %.1f m\302\263, rings %.2g s", room->id, (gdouble) room->volume,
		                          (gdouble) lrg_air_room_get_reverberation (room, 4));
		lrg_debug_draw_text (draw, &at, text, &c, 0.0f);
	}
	for (i = 0; snap != NULL && (self->overlay & LRG_EDITOR_AIR_OVERLAY_OPENINGS) && i < lrg_air_snapshot_get_n_openings (snap); i++)
	{
		const LrgAirOpening *o = lrg_air_snapshot_get_opening (snap, i);
		GrlColor             c = rgb (255, 170, 60);
		GrlVector3           min = vec (o->min);
		GrlVector3           max = vec (o->max);
		GrlVector3           from = vec (o->center);
		GrlVector3           to;
		g_autofree gchar    *text = g_strdup_printf ("%.2f m\302\262", (gdouble) o->area);

		to.x = from.x + 0.4f * o->normal[0];
		to.y = from.y + 0.4f * o->normal[1];
		to.z = from.z + 0.4f * o->normal[2];
		lrg_debug_draw_box (draw, &min, &max, &c, 0.0f);
		lrg_debug_draw_arrow (draw, &from, &to, 0.1f, &c, 0.0f);
		lrg_debug_draw_text (draw, &to, text, &c, 0.0f);
	}
}

static void
draw_walls (LrgEditorAirPanel *self,
            LrgDebugDraw      *draw)
{
	g_autoptr(LrgAirSnapshot) snap = ref_snapshot (self);
	LrgEditorView             view;

	if (snap == NULL || self->app->view == NULL)
		return;
	lrg_editor_view_state_get_view (self->app->view, -1, &view);
	_lrg_air_snapshot_debug_draw (snap, draw, LRG_AIR_DEBUG_WALLS, view.target, 3.0f);
}

static void
draw_ways (LrgEditorAirPanel *self,
           LrgDebugDraw      *draw)
{
	g_autoptr(GArray) all = sounds_now (self);
	guint             i;
	guint             k;

	for (i = 0; all != NULL && i < all->len; i++)
	{
		const EditorAirSound *s = &g_array_index (all, EditorAirSound, i);
		g_autofree gfloat    *way = NULL;
		GrlColor              c = s->path.in_sight ? rgb (90, 220, 110) : rgb (120, 170, 255);
		guint                 n;

		if (!s->in_air || !s->found)
			continue;
		way = lrg_air_paths_get_way (fresh_look (self)->paths, s->at, &n);
		for (k = 3; way != NULL && k + 2u < n; k += 3)
		{
			GrlVector3 a = vec (way + k - 3);
			GrlVector3 b = vec (way + k);

			lrg_debug_draw_line (draw, &a, &b, &c, 0.0f);
			if (k + 3u < n)
				lrg_debug_draw_sphere (draw, &b, 0.05f, &c, 0.0f);
		}
	}
}

static void
draw_slice (LrgEditorAirPanel *self,
            LrgDebugDraw      *draw)
{
	LrgAirFlow               *flow = playing_flow (self);
	g_autoptr(LrgAirState)    state = NULL;
	g_autoptr(LrgAirSnapshot) snap = NULL;
	gfloat                    min[3];
	gfloat                    max[3];
	guint                     n[3];
	gfloat                    h;
	guint                     k;

	if (flow == NULL || lrg_air_flow_get_grid (flow) == NULL)
		return;
	state = lrg_air_flow_ref_state (flow);
	snap = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (flow));
	lrg_air_snapshot_get_origin (snap, min);
	lrg_air_snapshot_get_n_cells (snap, 0, n);
	h = lrg_air_snapshot_get_cell_size (snap, 0);
	for (k = 0; k < 3; k++)
		max[k] = min[k] + h * (gfloat) n[k];
	g_clear_object (&self->slice);
	self->slice = lrg_air_slice_new (state, self->quantity, self->species, min, max, self->axis, self->at,
	                                 MAX (h, MAX (max[0] - min[0], max[2] - min[2]) / 128.0f));
	if (self->hold && self->high > self->low)
		lrg_air_slice_set_range (self->slice, self->low, self->high);
	else
		lrg_air_slice_get_range (self->slice, &self->low, &self->high);
	lrg_air_slice_debug_draw (self->slice, draw, 0.75f, self->arrows);
}

static void
label_clear (gpointer data)
{
	g_free (((Label *) data)->text);
}

static void
keep_labels (LrgEditorAirPanel *self,
             LrgDebugDraw      *draw)
{
	guint i;

	g_array_set_size (self->labels, 0);
	for (i = 0; i < lrg_debug_draw_get_count (draw); i++)
	{
		Label      label;
		GrlVector3 at;

		if (lrg_debug_draw_get_primitive_text (draw, i) == NULL || !lrg_debug_draw_get_primitive_point (draw, i, 0, &at)
		    || !lrg_debug_draw_get_primitive_color (draw, i, &label.color))
			continue;
		label.at[0] = at.x;
		label.at[1] = at.y;
		label.at[2] = at.z;
		label.text = g_strdup (lrg_debug_draw_get_primitive_text (draw, i));
		g_array_append_val (self->labels, label);
	}
}

static void
paint_labels (LrgEditorAirPanel   *self,
              LrgPaintList        *list,
              LrgTheme            *theme,
              const LrgEditorView *view,
              gfloat               ox,
              gfloat               oy,
              gfloat               scale)
{
	GrlFont     *font = lrg_theme_get_ui_font (theme);
	const gfloat fs = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL);
	guint        i;

	for (i = 0; i < self->labels->len; i++)
	{
		const Label *label = &g_array_index (self->labels, Label, i);
		GrlColor     back = rgb (0, 0, 0);
		GrlColor     ink = label->color;
		gfloat       x;
		gfloat       y;
		gfloat       w = 0.0f;
		gfloat       h = 0.0f;

		if (!lrg_editor_view_project (view, label->at, &x, &y, NULL))
			continue;
		lrg_paint_measure_text (font, label->text, fs, 0.0f, &w, &h);
		x = roundf (ox + x * scale - 0.5f * w);
		y = roundf (oy + y * scale - 0.5f * fs);
		back.a = 150;
		ink.a = 255;
		lrg_paint_list_rect (list, x - 5.0f, y - 2.0f, w + 10.0f, fs + 6.0f, 4.0f, &back);
		lrg_paint_list_text (list, font, label->text, x, y, fs, 0.0f, &ink);
	}
}

guint
lrg_editor_air_panel_record_overlay (LrgEditorAirPanel *self,
                                     LrgDebugDraw      *draw)
{
	gboolean parts;

	g_return_val_if_fail (LRG_IS_EDITOR_AIR_PANEL (self), 0);
	g_return_val_if_fail (LRG_IS_DEBUG_DRAW (draw), 0);

	lrg_debug_draw_clear (draw);
	if (self->app == NULL || lrg_editor_get_level (editor_of (self)) == NULL)
		return 0;
	lrg_debug_draw_push (draw);
	lrg_debug_draw_set_depth_test (draw, FALSE);
	/* while the level plays things are where the game has them */
	parts = (self->overlay & LRG_EDITOR_AIR_OVERLAY_PARTS) && has_parts (self);
	if ((parts || (self->overlay & LRG_EDITOR_AIR_OVERLAY_WAYS)) && playing_world (self) == NULL)
	{
		const Drawing to = { draw, lrg_editor_get_selection (editor_of (self)), parts };

		draw_node (lrg_level_get_root (lrg_editor_get_level (editor_of (self))), &to);
	}
	if (self->overlay & (LRG_EDITOR_AIR_OVERLAY_ROOMS | LRG_EDITOR_AIR_OVERLAY_OPENINGS))
		draw_rooms (self, draw);
	if (self->overlay & LRG_EDITOR_AIR_OVERLAY_WALLS)
		draw_walls (self, draw);
	if ((self->overlay & LRG_EDITOR_AIR_OVERLAY_WAYS) && playing_world (self) == NULL)
		draw_ways (self, draw);
	/* through ceilings, too: a floor plan is looked at from above */
	if (self->overlay & LRG_EDITOR_AIR_OVERLAY_SLICE)
		draw_slice (self, draw);
	lrg_debug_draw_pop (draw);
	keep_labels (self, draw);
	return lrg_debug_draw_get_count (draw);
}

static void
on_runtime_draw_overlay (GObject  *runtime,
                         gpointer  view,
                         gpointer  user_data)
{
	LrgEditorAirPanel *self = LRG_EDITOR_AIR_PANEL (user_data);

	if (self->overlay == 0)
		return;
	if (lrg_editor_air_panel_record_overlay (self, self->draw) > 0)
		lrg_debug_draw_draw_3d (self->draw);
	lrg_debug_draw_end_frame (self->draw);
}

/* ==========================================================================
 * Handles
 * ========================================================================== */

static LrgNode *
handled_node (LrgEditorAirPanel *self)
{
	LrgNode *node;

	if (self->app == NULL || !(self->overlay & LRG_EDITOR_AIR_OVERLAY_PARTS) || playing_world (self) != NULL)
		return NULL;
	node = selected_node (self);
	return node != NULL && !lrg_node_get_locked (node) && editor_air_is_part (node) ? node : NULL;
}

/* The handle at a place of the view, or -1.  The names of the values go in the
 * texts of the parts, so a handle needs none. */
static gint
hit_test (LrgEditorAirPanel   *self,
          const LrgEditorView *view,
          gfloat               u,
          gfloat               v)
{
	LrgNode          *node = handled_node (self);
	g_autoptr(GArray) handles = node != NULL ? editor_air_handles (node) : NULL;
	gint              best = -1;
	gfloat            nearest = HANDLE_R + 4.0f;
	guint             i;

	for (i = 0; handles != NULL && i < handles->len; i++)
	{
		gfloat x;
		gfloat y;
		gfloat far;

		if (!lrg_editor_view_project (view, g_array_index (handles, EditorAirHandle, i).at, &x, &y, NULL))
			continue;
		far = hypotf (x - u, y - v);
		if (far < nearest)
		{
			nearest = far;
			best = (gint) i;
		}
	}
	return best;
}

guint
lrg_editor_air_panel_paint_handles (LrgEditorAirPanel   *self,
                                    LrgPaintList        *list,
                                    LrgTheme            *theme,
                                    const LrgEditorView *view,
                                    gfloat               ox,
                                    gfloat               oy,
                                    gfloat               scale)
{
	LrgNode          *node;
	g_autoptr(GArray) handles = NULL;
	guint             n = 0;
	guint             i;

	g_return_val_if_fail (LRG_IS_EDITOR_AIR_PANEL (self), 0);
	g_return_val_if_fail (list != NULL && theme != NULL && view != NULL, 0);

	paint_labels (self, list, theme, view, ox, oy, scale);
	node = handled_node (self);
	handles = node != NULL ? editor_air_handles (node) : NULL;
	for (i = 0; handles != NULL && i < handles->len; i++)
	{
		const EditorAirHandle *h = &g_array_index (handles, EditorAirHandle, i);
		const gboolean         lit = (gint) i == (self->drag >= 0 ? self->drag : self->hot);
		const gfloat           r = HANDLE_R + (lit ? 2.0f : 0.0f);
		GrlColor               shadow = rgb (0, 0, 0);
		GrlColor               c = rgb (110, 230, 230);
		gfloat                 x;
		gfloat                 y;

		if (!lrg_editor_view_project (view, h->at, &x, &y, NULL))
			continue;
		shadow.a = 140;
		x = ox + x * scale;
		y = oy + y * scale;
		lrg_paint_list_circle (list, x, y + 1.0f, r + 1.5f, &shadow);
		lrg_paint_list_circle (list, x, y, r, lit ? &c : lrg_theme_get_color (theme, LRG_THEME_COLOR_SURFACE));
		lrg_paint_list_border (list, x - r, y - r, 2.0f * r, 2.0f * r, r, 2.0f, &c);
		if (lit)
		{
			LrgComponentDesc     *desc = g_ptr_array_index (lrg_node_get_components (node), h->component);
			const EditorAirField *field = editor_air_field (lrg_component_desc_get_type_name (desc), h->property);
			g_autofree gchar     *text = g_strdup_printf ("%s: %.3g", field != NULL ? field->label : h->property,
			                                              editor_air_number (desc, h->property));

			lrg_paint_list_text (list, lrg_theme_get_ui_font (theme), text, x + 12.0f, y - 8.0f,
			                     lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE), 0.0f, &c);
		}
		n++;
	}
	return n;
}

/* Sets the value without a step in the history: it gets one when it is let go. */
static void
pull (LrgEditorAirPanel   *self,
      const LrgEditorView *view,
      gfloat               u,
      gfloat               v,
      gboolean             snap)
{
	LrgNode          *node = lrg_editor_find_node (editor_of (self), self->drag_guid);
	LrgComponentDesc *desc;
	const EditorAirField *field;
	g_autofree gchar *hint = NULL;
	g_auto(GValue)    value = G_VALUE_INIT;
	gfloat            from[3];
	gfloat            way[3];
	gfloat            w[3];
	gfloat            b = 0.0f;
	gfloat            d = 0.0f;
	gfloat            e = 0.0f;
	gfloat            t;
	gdouble           number;
	gdouble           lo = 0.0;
	gdouble           hi = G_MAXFLOAT;
	guint             k;

	if (node == NULL || self->held.component >= lrg_node_get_components (node)->len)
		return;
	desc = g_ptr_array_index (lrg_node_get_components (node), self->held.component);
	lrg_editor_view_get_ray (view, u, v, from, way);
	for (k = 0; k < 3; k++)
	{
		w[k] = self->held.from[k] - from[k];
		b += self->held.axis[k] * way[k];
		d += self->held.axis[k] * w[k];
		e += way[k] * w[k];
	}
	/* seen along the axis there is no telling how far it goes */
	if (1.0f - b * b < 1e-4f)
		return;
	t = (b * e - d) / (1.0f - b * b);
	number = MAX (t, 0.0f) * self->held.factor;
	if (snap)
		number = number > 1.0 ? floor (number * 2.0 + 0.5) * 0.5 : floor (number * 20.0 + 0.5) * 0.05;
	field = editor_air_field (lrg_component_desc_get_type_name (desc), self->held.property);
	hint = field != NULL ? editor_air_field_hint (field) : NULL;
	if (hint != NULL)
		(void) lrg_property_hint_parse_range (hint, &lo, &hi, NULL);
	number = CLAMP (floor (number * 1000.0 + 0.5) * 0.001, lo, hi);
	/* a box of nothing would take its handles with it */
	number = MAX (number, 0.01);
	if (G_IS_VALUE (&self->before) && G_VALUE_HOLDS_DOUBLE (&self->before))
	{
		g_value_init (&value, G_TYPE_DOUBLE);
		g_value_set_double (&value, number);
	}
	else
	{
		g_value_init (&value, G_TYPE_FLOAT);
		g_value_set_float (&value, (gfloat) number);
	}
	lrg_component_desc_set_value (desc, self->held.property, &value);
	self->pulled = editor_air_number (desc, self->held.property);
	queue_viewports (self);
}

static void
put_back (LrgEditorAirPanel *self)
{
	LrgNode *node = lrg_editor_find_node (editor_of (self), self->drag_guid);

	if (node != NULL && self->held.component < lrg_node_get_components (node)->len)
	{
		LrgComponentDesc *desc = g_ptr_array_index (lrg_node_get_components (node), self->held.component);

		if (self->had_before)
			lrg_component_desc_set_value (desc, self->held.property, &self->before);
		else
			lrg_component_desc_remove (desc, self->held.property);
	}
}

static void
let_go (LrgEditorAirPanel *self)
{
	self->drag = -1;
	if (G_IS_VALUE (&self->before))
		g_value_unset (&self->before);
	g_clear_pointer (&self->drag_guid, g_free);
}

/* Whether the pull is still what it was.  An undo, or a program, may change the
 * level under it: then it ends without a step of its own, which would take the
 * steps to redo away.  The value goes back unless that change has set it. */
static gboolean
still_held (LrgEditorAirPanel *self)
{
	LrgNode *node;

	if (editor_air_look (editor_of (self))->changed == self->drag_of)
		return TRUE;
	node = lrg_editor_find_node (editor_of (self), self->drag_guid);
	if (node != NULL && self->held.component < lrg_node_get_components (node)->len)
	{
		LrgComponentDesc *desc = g_ptr_array_index (lrg_node_get_components (node), self->held.component);

		if (lrg_component_desc_get_value (desc, self->held.property) != NULL
		    && editor_air_number (desc, self->held.property) == self->pulled)
			put_back (self);
	}
	let_go (self);
	queue_viewports (self);
	return FALSE;
}

gboolean
editor_air_panel_is_pulling (LrgEditorApp *app)
{
	LrgEditorAirPanel *self = lrg_editor_air_panel_find (app);

	return self != NULL && self->drag >= 0;
}

gboolean
lrg_editor_air_panel_handle_press (LrgEditorAirPanel   *self,
                                   const LrgEditorView *view,
                                   gint                 button,
                                   gfloat               u,
                                   gfloat               v)
{
	LrgNode          *node;
	g_autoptr(GArray) handles = NULL;
	const GValue     *stored;
	LrgComponentDesc *desc;
	gint              hit;

	g_return_val_if_fail (LRG_IS_EDITOR_AIR_PANEL (self) && view != NULL, FALSE);

	if (self->drag >= 0)
	{
		if (button != (gint) GRL_MOUSE_BUTTON_LEFT && still_held (self))
		{
			put_back (self);
			let_go (self);
			queue_viewports (self);
		}
		return TRUE;
	}
	if (button != (gint) GRL_MOUSE_BUTTON_LEFT)
		return FALSE;
	hit = hit_test (self, view, u, v);
	if (hit < 0)
		return FALSE;
	node = handled_node (self);
	handles = editor_air_handles (node);
	self->held = g_array_index (handles, EditorAirHandle, hit);
	self->drag = self->hot = hit;
	self->drag_guid = g_strdup (lrg_node_get_guid (node));
	self->drag_of = editor_air_look (editor_of (self))->changed;
	desc = g_ptr_array_index (lrg_node_get_components (node), self->held.component);
	stored = lrg_component_desc_get_value (desc, self->held.property);
	self->had_before = stored != NULL;
	self->pulled = editor_air_number (desc, self->held.property);
	if (stored != NULL)
	{
		g_value_init (&self->before, G_VALUE_TYPE (stored));
		g_value_copy (stored, &self->before);
	}
	return TRUE;
}

gboolean
lrg_editor_air_panel_handle_motion (LrgEditorAirPanel   *self,
                                    const LrgEditorView *view,
                                    gfloat               u,
                                    gfloat               v,
                                    gboolean             snap,
                                    gboolean            *repaint)
{
	gint hot;

	g_return_val_if_fail (LRG_IS_EDITOR_AIR_PANEL (self) && view != NULL, FALSE);

	if (repaint != NULL)
		*repaint = FALSE;
	if (self->drag >= 0)
	{
		if (still_held (self))
			pull (self, view, u, v, snap);
		return TRUE;
	}
	hot = hit_test (self, view, u, v);
	if (hot != self->hot && repaint != NULL)
		*repaint = TRUE;
	self->hot = hot;
	return FALSE;
}

gboolean
lrg_editor_air_panel_handle_release (LrgEditorAirPanel *self)
{
	LrgNode       *node;
	g_auto(GValue) now = G_VALUE_INIT;
	const GValue  *stored = NULL;

	g_return_val_if_fail (LRG_IS_EDITOR_AIR_PANEL (self), FALSE);

	if (self->drag < 0)
		return FALSE;
	if (!still_held (self))
		return TRUE;
	node = lrg_editor_find_node (editor_of (self), self->drag_guid);
	if (node != NULL && self->held.component < lrg_node_get_components (node)->len)
		stored = lrg_component_desc_get_value (g_ptr_array_index (lrg_node_get_components (node), self->held.component), self->held.property);
	if (stored != NULL)
	{
		g_value_init (&now, G_VALUE_TYPE (stored));
		g_value_copy (stored, &now);
		/* from what it was to what it is: one step */
		put_back (self);
		(void) lrg_editor_set_component_value (editor_of (self), node, self->held.component, self->held.property, &now, FALSE);
	}
	let_go (self);
	return TRUE;
}

/* ==========================================================================
 * What the panel does
 * ========================================================================== */

/* The things of @found are there. */
static gboolean
breathe (LrgEditorAirPanel  *self,
         EditorAirFound     *found,
         GError            **error)
{
	g_autoptr(GError) local = NULL;
	guint             named;
	guint             plain;
	gboolean          any;

	any = editor_air_found_breathe (found, editor_of (self), "medium", &named, &plain, &local);
	if (local != NULL)
	{
		g_propagate_error (error, g_steal_pointer (&local));
		return FALSE;
	}
	if (any)
		editor_app_notify (self->app, plain > 0 ? EDITOR_NOTIFY_WARNING : EDITOR_NOTIFY_SUCCESS,
		                   "The level breathes. %u materials by name%s", named, plain > 0 ? "; some things say nothing, see the top of the list" : "");
	else
		editor_app_notify (self->app, EDITOR_NOTIFY_INFO, "The level breathes already");
	self->asked = TRUE;
	lrg_editor_air_panel_set_page (self, LRG_EDITOR_AIR_PAGE_MATERIALS);
	return any;
}

gboolean
lrg_editor_air_panel_breathe (LrgEditorAirPanel  *self,
                              GError            **error)
{
	g_autoptr(EditorAirFound) found = NULL;

	g_return_val_if_fail (LRG_IS_EDITOR_AIR_PANEL (self), FALSE);
	if (editor_of (self) == NULL)
		return FALSE;
	found = editor_air_look_ask (editor_of (self), editor_app_base_dir (self->app), error);
	if (found == NULL)
		return FALSE;
	/* names and the box come with the reading: this waits for no rooms */
	(void) editor_air_found_things (found, editor_of (self), TRUE);
	return breathe (self, found, error);
}

/* Goes on with the click on the button, when the things of the level are there. */
static void
breathe_turn (LrgEditorAirPanel *self)
{
	g_autoptr(EditorAirFound) found = NULL;
	g_autoptr(GError)         error = NULL;

	if (self->breathing == NULL || !editor_air_found_things (self->breathing, editor_of (self), FALSE))
		return;
	found = g_steal_pointer (&self->breathing);
	(void) breathe (self, found, &error);
	if (error != NULL)
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "%s", error->message);
	sync_widgets (self);
}

guint
lrg_editor_air_panel_check (LrgEditorAirPanel *self)
{
	g_autoptr(GError) error = NULL;

	g_return_val_if_fail (LRG_IS_EDITOR_AIR_PANEL (self), 0);
	if (!look_now (self, &error))
	{
		if (self->app != NULL)
			editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "%s", error != NULL ? error->message : "There is no level");
		return 0;
	}
	sync_widgets (self);
	return lrg_air_report_get_n_findings (editor_air_look (editor_of (self))->found->report);
}

LrgEditorJob *
lrg_editor_air_panel_bake (LrgEditorAirPanel  *self,
                           GError            **error)
{
	LrgEditorJob *job;

	g_return_val_if_fail (LRG_IS_EDITOR_AIR_PANEL (self) && self->app != NULL, NULL);
	/* one that runs is refused before anything is looked at */
	if (!is_baking (self) && !look_now (self, error))
		return NULL;
	job = editor_air_bake_start (self->app->server, editor_air_look (editor_of (self))->found, lrg_text_input_get_text (self->bake_output),
	                             (guint) CLAMP (lrg_combo_box_get_selected (self->bake_cells), 0, 2),
	                             (gfloat) lrg_spin_box_get_value (self->bake_seconds), error);
	sync_widgets (self);
	return job;
}

static void
bake_or_cancel (LrgEditorAirPanel *self)
{
	g_autoptr(GError) error = NULL;

	if (is_baking (self))
		lrg_editor_job_cancel (bake_job (self));
	else if (self->then_bake)
		self->then_bake = FALSE;
	else if (!editor_air_look_is_new (editor_air_look (editor_of (self))))
		/* the rooms first; editor_air_panel_tick() goes on from there */
		self->then_bake = TRUE;
	else if (lrg_editor_air_panel_bake (self, &error) == NULL)
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "%s", error->message);
	sync_widgets (self);
}

static void
on_page (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorAirPanel *self = LRG_EDITOR_AIR_PANEL (user_data);
	guint              i;

	for (i = 0; i < N_PAGES; i++)
		if (chip == self->page_chips[i])
			lrg_editor_air_panel_set_page (self, (LrgEditorAirPage) i);
}

static void
on_overlay (LrgWidget *chip,
            gpointer   user_data)
{
	LrgEditorAirPanel *self = LRG_EDITOR_AIR_PANEL (user_data);
	guint              i;

	for (i = 0; i < G_N_ELEMENTS (self->overlay_chips); i++)
		if (chip == self->overlay_chips[i])
			lrg_editor_air_panel_set_overlay (self, self->overlay ^ (LrgEditorAirOverlay) (1u << i));
}

static void
on_breathe (LrgWidget *chip,
            gpointer   user_data)
{
	g_autoptr(GError)  error = NULL;
	LrgEditorAirPanel *self = LRG_EDITOR_AIR_PANEL (user_data);

	/* a second click while the level is read is the same wish */
	if (editor_of (self) == NULL || self->breathing != NULL)
		return;
	self->breathing = editor_air_look_ask (editor_of (self), editor_app_base_dir (self->app), &error);
	if (self->breathing == NULL)
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "%s", error != NULL ? error->message : "There is no level");
	/* a small level is done with the click, else editor_air_panel_tick() goes on */
	breathe_turn (self);
	sync_widgets (self);
}

static void
on_check (LrgWidget *chip,
          gpointer   user_data)
{
	LRG_EDITOR_AIR_PANEL (user_data)->asked = TRUE;
	sync_widgets (LRG_EDITOR_AIR_PANEL (user_data));
}

static void
on_bake (LrgWidget *chip,
         gpointer   user_data)
{
	bake_or_cancel (LRG_EDITOR_AIR_PANEL (user_data));
}

static void
on_arrows (LrgWidget *chip,
           gpointer   user_data)
{
	LRG_EDITOR_AIR_PANEL (user_data)->arrows = !LRG_EDITOR_AIR_PANEL (user_data)->arrows;
	sync_widgets (LRG_EDITOR_AIR_PANEL (user_data));
}

static void
on_hold (LrgWidget *chip,
         gpointer   user_data)
{
	LRG_EDITOR_AIR_PANEL (user_data)->hold = !LRG_EDITOR_AIR_PANEL (user_data)->hold;
	sync_widgets (LRG_EDITOR_AIR_PANEL (user_data));
}

static void
set_of_level (LrgEditorAirPanel *self,
              const gchar       *property,
              const GValue      *value,
              gboolean           merge)
{
	AirPlace air = air_of_level (self);

	if (air.node != NULL)
		(void) lrg_editor_set_component_value (editor_of (self), air.node, air.component, property, value, merge);
}

static void
on_quality (LrgComboBox *box,
            gpointer     user_data)
{
	LrgEditorAirPanel *self = LRG_EDITOR_AIR_PANEL (user_data);
	g_auto(GValue)     value = G_VALUE_INIT;

	if (self->syncing || lrg_combo_box_get_selected (box) < 0)
		return;
	g_value_init (&value, LRG_TYPE_AIR_QUALITY);
	g_value_set_enum (&value, lrg_combo_box_get_selected (box));
	set_of_level (self, "quality", &value, FALSE);
}

static void
on_budget (LrgSpinBox *box,
           gpointer    user_data)
{
	LrgEditorAirPanel *self = LRG_EDITOR_AIR_PANEL (user_data);
	g_auto(GValue)     value = G_VALUE_INIT;

	if (self->syncing)
		return;
	g_value_init (&value, G_TYPE_FLOAT);
	g_value_set_float (&value, (gfloat) lrg_spin_box_get_value (box));
	set_of_level (self, "budget", &value, TRUE);
}

static void
on_material (LrgComboBox *box,
             gpointer     user_data)
{
	LrgEditorAirPanel  *self = LRG_EDITOR_AIR_PANEL (user_data);
	LrgEditorSelection *selection;
	g_autoptr(GPtrArray) nodes = NULL;
	guint               i;

	if (self->syncing || lrg_combo_box_get_selected (box) < 0 || selected_node (self) == NULL)
		return;
	selection = lrg_editor_get_selection (editor_of (self));
	nodes = lrg_editor_selection_get_nodes (selection) != NULL
	        ? g_ptr_array_ref (lrg_editor_selection_get_nodes (selection)) : g_ptr_array_new ();
	lrg_editor_begin_group (editor_of (self), "Set Air Material");
	for (i = 0; i < nodes->len; i++)
		(void) editor_air_set_material (editor_of (self), g_ptr_array_index (nodes, i),
		                                lrg_air_material_list_presets ()[lrg_combo_box_get_selected (box)]);
	/* the level is looked at again when it has been still for a moment */
	lrg_editor_end_group (editor_of (self));
}

static void
on_slice_box (LrgComboBox *box,
              gpointer     user_data)
{
	LrgEditorAirPanel *self = LRG_EDITOR_AIR_PANEL (user_data);
	const gint         axis = lrg_combo_box_get_selected (self->axis_box);

	if (self->syncing)
		return;
	self->hold = self->hold && box != self->quantity_box;
	lrg_editor_air_panel_set_slice (self, (LrgAirQuantity) MAX (lrg_combo_box_get_selected (self->quantity_box), 0),
	                                (LrgAirSpecies) MAX (lrg_combo_box_get_selected (self->species_box), 0), axis == 0 ? 1 : axis == 1 ? 2 : 0,
	                                self->at);
}

static void
on_slice_at (LrgSpinBox *box,
             gpointer    user_data)
{
	LrgEditorAirPanel *self = LRG_EDITOR_AIR_PANEL (user_data);

	if (!self->syncing)
		lrg_editor_air_panel_set_slice (self, self->quantity, self->species, self->axis, (gfloat) lrg_spin_box_get_value (box));
}

LrgEditorAirPage
lrg_editor_air_panel_get_page (LrgEditorAirPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_AIR_PANEL (self), LRG_EDITOR_AIR_PAGE_LEVEL);
	return self->page;
}

void
lrg_editor_air_panel_set_page (LrgEditorAirPanel *self,
                               LrgEditorAirPage   page)
{
	g_return_if_fail (LRG_IS_EDITOR_AIR_PANEL (self) && (guint) page < N_PAGES);

	self->page = page;
	sync_widgets (self);
}

LrgEditorAirOverlay
lrg_editor_air_panel_get_overlay (LrgEditorAirPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_AIR_PANEL (self), 0);
	return self->overlay;
}

void
lrg_editor_air_panel_set_overlay (LrgEditorAirPanel   *self,
                                  LrgEditorAirOverlay  overlay)
{
	g_return_if_fail (LRG_IS_EDITOR_AIR_PANEL (self));

	self->overlay = overlay & 63u;
	queue_viewports (self);
	sync_widgets (self);
}

void
lrg_editor_air_panel_set_slice (LrgEditorAirPanel *self,
                                LrgAirQuantity     quantity,
                                LrgAirSpecies      species,
                                guint              axis,
                                gfloat             at)
{
	g_return_if_fail (LRG_IS_EDITOR_AIR_PANEL (self) && axis < 3 && (guint) species < LRG_AIR_N_SPECIES);

	self->quantity = quantity;
	self->species = species;
	self->axis = axis;
	self->at = at;
	lrg_editor_air_panel_set_overlay (self, self->overlay | LRG_EDITOR_AIR_OVERLAY_SLICE);
}

/* Once a frame, whichever panel is shown: the level is looked at again when it has
 * been still for a moment and somebody wants to know.  It is read here; what takes
 * long goes on beside the editor. */
void
editor_air_panel_tick (LrgEditorApp *app)
{
	LrgEditorAirPanel *self = lrg_editor_air_panel_find (app);
	EditorAirLook     *look;
	LrgNode           *node;
	const gboolean     needed = self != NULL && (self->asked || self->then_bake);
	gboolean           wanted;

	if (self == NULL || self->drag >= 0)
		return;
	breathe_turn (self);
	if (lrg_editor_get_level (app->editor) == NULL)
		return;
	if (playing_world (self) != NULL && !needed)
	{
		/* the game wants the threads, and the panel shows the game */
		editor_air_look_stop (app->editor);
		return;
	}
	look = editor_air_look (app->editor);
	editor_air_look_turn (app->editor);
	/* a program may have asked for this one */
	if (look->found != NULL && look->found->of != self->drawn_of)
	{
		self->drawn_of = look->found->of;
		queue_viewports (self);
	}
	if (editor_air_look_is_new (look))
	{
		/* a bake says so itself */
		if (self->asked && !self->then_bake && look->found->error != NULL)
			editor_app_notify (app, EDITOR_NOTIFY_ERROR, "%s", look->found->error->message);
		self->asked = FALSE;
		if (self->then_bake)
		{
			self->then_bake = FALSE;
			bake_or_cancel (self);
		}
		return;
	}
	if (look->coming != NULL)
		return;
	node = selected_node (self);
	wanted = needed || (self->overlay & ~(LRG_EDITOR_AIR_OVERLAY_PARTS | LRG_EDITOR_AIR_OVERLAY_SLICE)) != 0
	         || (node != NULL && editor_air_is_part (node))
	         || (self->page != LRG_EDITOR_AIR_PAGE_LEVEL && self->page != LRG_EDITOR_AIR_PAGE_SLICE
	             && editor_app_panel_is_shown (app, LRG_EDITOR_AIR_PANEL_ID));
	if (!wanted || (!needed && (look->blocked > PATIENCE || g_get_monotonic_time () - look->since < STILL_FOR)))
		return;
	/* when it cannot be made the next frame says so */
	(void) editor_air_look_begin (app->editor, editor_app_base_dir (app), NULL);
	queue_viewports (self);
}

/* The words of the last look about a node, one a line; NULL for none.  @out_new:
 * whether the level is still as it was then. */
gchar *
editor_air_panel_warnings (LrgEditorApp *app,
                           LrgNode      *node,
                           gboolean     *out_new)
{
	EditorAirLook     *look = editor_air_look (app->editor);
	g_autoptr(GString) all = g_string_new (NULL);
	guint              i;

	*out_new = editor_air_look_is_new (look);
	for (i = 0; look->found != NULL && look->found->report != NULL && i < lrg_air_report_get_n_findings (look->found->report); i++)
	{
		const LrgAirFinding *f = lrg_air_report_get_finding (look->found->report, i);
		/* what is said of the whole level belongs to its air */
		const gboolean       mine = f->guid != NULL ? g_strcmp0 (f->guid, lrg_node_get_guid (node)) == 0
		                                      : lrg_node_find_component (node, "air3d") != NULL;

		if (mine)
			g_string_append_printf (all, "%s%s", all->len > 0 ? "\n" : "", f->text);
	}
	return all->len > 0 ? g_strdup (all->str) : NULL;
}

/* ==========================================================================
 * In the inspector
 * ========================================================================== */

typedef struct
{
	LrgEditorApp *app;           /* weak */
	gchar        *type;          /* of the component it stands under */
	LrgNode      *node;          /* what it was made for; only compared */
	guint         seen;
} Warning;

static void
warning_free (gpointer data)
{
	Warning *w = data;

	g_clear_weak_pointer (&w->app);
	g_free (w->type);
	g_free (w);
}

/* The first part of the air on a node speaks for all of it. */
static gboolean
speaks_for (LrgNode     *node,
            const gchar *type)
{
	GPtrArray *components = lrg_node_get_components (node);
	guint      i;

	for (i = 0; i < components->len; i++)
	{
		const gchar *t = lrg_component_desc_get_type_name (g_ptr_array_index (components, i));

		if (editor_air_is_type (t))
			return strcmp (t, type) == 0;
	}
	return FALSE;
}

static gboolean
warning_step (LrgCustomWidget *widget,
              gfloat           delta_time,
              gpointer         user_data)
{
	Warning            *w = user_data;
	LrgEditorSelection *selection = w->app != NULL ? lrg_editor_get_selection (w->app->editor) : NULL;
	LrgNode            *node = selection != NULL ? lrg_editor_selection_get_primary (selection) : NULL;
	EditorAirLook      *look = w->app != NULL ? editor_air_look (w->app->editor) : NULL;
	g_autofree gchar   *text = NULL;
	gboolean            fresh;

	if (look == NULL || (node == w->node && (look->found != NULL ? look->found->of : 0) == w->seen))
		return FALSE;
	w->node = node;
	w->seen = look->found != NULL ? look->found->of : 0;
	if (node != NULL && speaks_for (node, w->type))
		text = editor_air_panel_warnings (w->app, node, &fresh);
	note_set (LRG_WIDGET (widget), text != NULL ? text : "");
	return TRUE;
}

LrgWidget *
editor_air_warning_new (LrgEditorApp *app,
                        const gchar  *type)
{
	static const LrgCustomWidgetFuncs funcs = { note_measure, note_paint, warning_step, NULL, { NULL } };
	LrgWidget                        *widget = LRG_WIDGET (lrg_custom_widget_new ());
	g_autofree gchar                 *name = g_strconcat ("inspector-air-warning-", type, NULL);
	Warning                          *w = g_new0 (Warning, 1);

	g_set_weak_pointer (&w->app, app);
	w->type = g_strdup (type);
	w->seen = G_MAXUINT;
	lrg_widget_set_name (widget, name);
	lrg_custom_widget_set_funcs (LRG_CUSTOM_WIDGET (widget), &funcs, w, warning_free);
	g_object_set_data (G_OBJECT (widget), NOTE_KEY "-warns", GINT_TO_POINTER (1));
	return widget;
}

/* ==========================================================================
 * Actions and IPC
 * ========================================================================== */

static void
a_show (gpointer data)
{
	LrgEditorAirPanel *self = data;

	if (self->app != NULL)
		editor_app_show_panel (self->app, LRG_EDITOR_AIR_PANEL_ID);
}

static void
a_breathe (gpointer data)
{
	a_show (data);
	on_breathe (NULL, data);
}

static void
a_check (gpointer data)
{
	a_show (data);
	((LrgEditorAirPanel *) data)->asked = TRUE;
	lrg_editor_air_panel_set_page (data, LRG_EDITOR_AIR_PAGE_CHECK);
}

static void
a_bake (gpointer data)
{
	a_show (data);
	lrg_editor_air_panel_set_page (data, LRG_EDITOR_AIR_PAGE_BAKE);
	bake_or_cancel (data);
}

static void
a_cancel (gpointer data)
{
	bake_or_cancel (data);
}

static gboolean
en_idle (gpointer data)
{
	return !is_baking (data);
}

static gboolean
en_baking (gpointer data)
{
	return is_baking (data);
}

typedef struct
{
	LrgEditorAirPanel   *panel;
	LrgEditorAirOverlay  flag;
} Toggle;

static void
a_overlay (gpointer data)
{
	Toggle *t = data;

	lrg_editor_air_panel_set_overlay (t->panel, t->panel->overlay ^ t->flag);
}

static gboolean
overlay_checked (gpointer data)
{
	return (((Toggle *) data)->panel->overlay & ((Toggle *) data)->flag) != 0;
}

static LrgEditorAirPanel *
panel_of (gpointer   user_data,
          GError   **error)
{
	LrgEditorAirPanel *self = lrg_editor_air_panel_find (LRG_EDITOR_APP (user_data));

	if (self == NULL)
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "No Air panel");
	return self;
}

/* The panel is shown at once; the reply comes when the page has what it is for. */
typedef struct
{
	LrgEditorApp   *app;             /* it stops its server before it goes */
	EditorAirFound *found;           /* NULL when no look is needed */
	JsonNode       *reply;
} Show;

static void
show_free (gpointer data)
{
	Show *show = data;

	g_clear_pointer (&show->found, editor_air_found_unref);
	g_clear_pointer (&show->reply, json_node_unref);
	g_free (show);
}

static gboolean
show_turn (LrgEditorServer  *server,
           gpointer          data,
           gboolean          wait,
           JsonNode        **result,
           GError          **error)
{
	Show              *show = data;
	LrgEditorAirPanel *self;

	if (show->found != NULL && !editor_air_found_turn (show->found, show->app->editor, wait))
		return FALSE;
	self = lrg_editor_air_panel_find (show->app);
	if (self != NULL)
		sync_widgets (self);
	*result = g_steal_pointer (&show->reply);
	return TRUE;
}

/* air.show {page?, overlay?: ["rooms", ...]} */
static JsonNode *
m_show (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorAirPanel *self = panel_of (user_data, error);
	Show              *show;
	gint               page = self != NULL ? (gint) self->page : 0;
	JsonObject        *o;
	JsonArray         *shown;
	guint              i;

	if (self == NULL || !sp_enum (params, "page", LRG_TYPE_EDITOR_AIR_PAGE, &page, error))
		return NULL;
	if (sp_has (params, "overlay"))
	{
		g_autoptr(GFlagsClass) klass = g_type_class_ref (LRG_TYPE_EDITOR_AIR_OVERLAY);
		JsonArray             *a;
		guint                  flags = 0;

		if (!JSON_NODE_HOLDS_ARRAY (json_object_get_member (params, "overlay")))
		{
			sp_bad (error, "overlay", "an array of names");
			return NULL;
		}
		a = json_object_get_array_member (params, "overlay");
		for (i = 0; i < json_array_get_length (a); i++)
		{
			JsonNode    *e = json_array_get_element (a, i);
			GFlagsValue *f = JSON_NODE_HOLDS_VALUE (e) && json_node_get_value_type (e) == G_TYPE_STRING
			                 ? g_flags_get_value_by_nick (klass, json_node_get_string (e)) : NULL;

			if (f == NULL)
			{
				sp_bad (error, "overlay", "made of parts, rooms, openings, walls, ways and slice");
				return NULL;
			}
			flags |= f->value;
		}
		lrg_editor_air_panel_set_overlay (self, (LrgEditorAirOverlay) flags);
	}
	lrg_editor_air_panel_set_page (self, (LrgEditorAirPage) page);
	editor_app_show_panel (LRG_EDITOR_APP (user_data), LRG_EDITOR_AIR_PANEL_ID);
	sync_widgets (self);
	o = json_object_new ();
	json_object_set_string_member (o, "page", page_names[self->page]);
	shown = json_array_new ();
	for (i = 0; i < 6; i++)
		if (self->overlay & (1u << i))
		{
			g_autoptr(GFlagsClass) klass = g_type_class_ref (LRG_TYPE_EDITOR_AIR_OVERLAY);

			json_array_add_string_element (shown, g_flags_get_first_value (klass, 1u << i)->value_nick);
		}
	json_object_set_array_member (o, "overlay", shown);
	show = g_new0 (Show, 1);
	show->app = LRG_EDITOR_APP (user_data);
	show->reply = sp_node (o);
	/* a level that cannot be made is shown as one that says nothing */
	if (self->page != LRG_EDITOR_AIR_PAGE_LEVEL && self->page != LRG_EDITOR_AIR_PAGE_SLICE && playing_world (self) == NULL)
		show->found = editor_air_look_ask (editor_of (self), editor_app_base_dir (self->app), NULL);
	return editor_server_later (server, show_turn, show, show_free, error);
}

/* air.slice {quantity?, gas?, axis?: x|y|z, at?, low?, high?, arrows?} */
static JsonNode *
m_slice (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	LrgEditorAirPanel *self = panel_of (user_data, error);
	const gchar       *axis;
	gint               quantity;
	gint               species;
	gdouble            at;
	gdouble            low;
	gdouble            high;
	gboolean           arrows;
	JsonObject        *o;

	if (self == NULL)
		return NULL;
	quantity = (gint) self->quantity;
	species = (gint) self->species;
	at = self->at;
	low = self->low;
	high = self->high;
	arrows = self->arrows;
	if (!sp_enum (params, "quantity", LRG_TYPE_AIR_QUANTITY, &quantity, error) || !sp_enum (params, "gas", LRG_TYPE_AIR_SPECIES, &species, error)
	    || !sp_str (params, "axis", FALSE, &axis, error) || !sp_num (params, "at", -1e6, 1e6, &at, error)
	    || !sp_num (params, "low", -1e9, 1e9, &low, error) || !sp_num (params, "high", -1e9, 1e9, &high, error)
	    || !sp_bool (params, "arrows", &arrows, error))
		return NULL;
	if (axis != NULL && strcmp (axis, "x") != 0 && strcmp (axis, "y") != 0 && strcmp (axis, "z") != 0)
	{
		sp_bad (error, "axis", "x, y or z");
		return NULL;
	}
	self->arrows = arrows;
	self->hold = sp_has (params, "low") || sp_has (params, "high");
	if (self->hold && !(high > low))
	{
		self->hold = FALSE;
		sp_bad (error, "high", "more than 'low'");
		return NULL;
	}
	self->low = (gfloat) low;
	self->high = (gfloat) high;
	lrg_editor_air_panel_set_slice (self, (LrgAirQuantity) quantity, (LrgAirSpecies) species, axis != NULL ? (guint) (*axis - 'x') : self->axis,
	                                (gfloat) at);
	o = json_object_new ();
	json_object_set_string_member (o, "quantity", sp_nick (LRG_TYPE_AIR_QUANTITY, quantity));
	json_object_set_boolean_member (o, "playing", playing_flow (self) != NULL);
	if (playing_flow (self) != NULL)
	{
		g_autoptr(LrgDebugDraw) draw = lrg_debug_draw_new ();
		gfloat                  from;
		gfloat                  to;

		draw_slice (self, draw);
		lrg_air_slice_get_range (self->slice, &from, &to);
		json_object_set_double_member (o, "low", from);
		json_object_set_double_member (o, "high", to);
		json_object_set_string_member (o, "unit", lrg_air_slice_get_unit (self->slice));
	}
	return sp_node (o);
}

/* ==========================================================================
 * Widget
 * ========================================================================== */

static gboolean
lrg_editor_air_panel_step (LrgWidget *widget,
                           gfloat     delta_time)
{
	LrgEditorAirPanel *self = LRG_EDITOR_AIR_PANEL (widget);
	LrgWidgetClass    *parent = LRG_WIDGET_CLASS (lrg_editor_air_panel_parent_class);
	const gboolean     busy = parent->step != NULL && parent->step (widget, delta_time);

	sync_widgets (self);
	return busy || is_baking (self) || playing_world (self) != NULL
	       || (self->app != NULL && editor_air_look (editor_of (self))->coming != NULL);
}

static void
lrg_editor_air_panel_layout_children (LrgContainer *container)
{
	LrgEditorAirPanel *self = LRG_EDITOR_AIR_PANEL (container);

	if (self->scroll == NULL)
		return;
	editor_panel_place_column (container, self->top, self->scroll, NULL);
}

static void
lrg_editor_air_panel_dispose (GObject *object)
{
	LrgEditorAirPanel *self = LRG_EDITOR_AIR_PANEL (object);

	if (self->app != NULL && g_object_get_data (G_OBJECT (self->app), PANEL_KEY) == self)
		g_object_set_data (G_OBJECT (self->app), PANEL_KEY, NULL);
	if (self->runtime != NULL && self->overlay_id != 0)
		g_signal_handler_disconnect (self->runtime, self->overlay_id);
	self->overlay_id = 0;
	g_clear_weak_pointer (&self->runtime);
	g_clear_weak_pointer (&self->app);
	g_clear_object (&self->draw);
	g_clear_object (&self->slice);
	g_clear_pointer (&self->breathing, editor_air_found_unref);
	self->scroll = NULL;
	G_OBJECT_CLASS (lrg_editor_air_panel_parent_class)->dispose (object);
}

static void
lrg_editor_air_panel_finalize (GObject *object)
{
	LrgEditorAirPanel *self = LRG_EDITOR_AIR_PANEL (object);

	let_go (self);
	g_array_unref (self->labels);
	g_array_unref (self->costs.rows);
	g_array_unref (self->rooms.rows);
	g_array_unref (self->openings.rows);
	g_array_unref (self->things.rows);
	g_array_unref (self->sounds.rows);
	g_array_unref (self->findings.rows);
	G_OBJECT_CLASS (lrg_editor_air_panel_parent_class)->finalize (object);
}

static void
lrg_editor_air_panel_class_init (LrgEditorAirPanelClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_air_panel_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_air_panel_finalize;
	LRG_WIDGET_CLASS (klass)->step = lrg_editor_air_panel_step;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_editor_air_panel_layout_children;
}

static void
list_init (List        *list,
           const gchar *empty,
           gboolean     wraps)
{
	list->rows = g_array_new (FALSE, TRUE, sizeof (Row));
	g_array_set_clear_func (list->rows, row_clear);
	list->empty = (gchar *) empty;
	list->wraps = wraps;
	list->selected = -1;
}

static void
lrg_editor_air_panel_init (LrgEditorAirPanel *self)
{
	self->draw = lrg_debug_draw_new ();
	self->labels = g_array_new (FALSE, FALSE, sizeof (Label));
	g_array_set_clear_func (self->labels, label_clear);
	self->overlay = LRG_EDITOR_AIR_OVERLAY_PARTS;
	self->drag = self->hot = -1;
	self->axis = 1;
	self->at = 1.2f;
	self->species = LRG_AIR_CARBON_DIOXIDE;
	self->arrows = TRUE;
	list_init (&self->costs, "Play the level to see what the air costs", FALSE);
	list_init (&self->rooms, "No rooms", FALSE);
	list_init (&self->openings, "No openings between rooms", FALSE);
	list_init (&self->things, "Nothing that air would stop at", FALSE);
	list_init (&self->sounds, "Nothing here makes a sound", FALSE);
	list_init (&self->findings, "Nothing to say", TRUE);
}

static gpointer
add_to (gpointer box,
        gpointer child)
{
	lrg_container_add_child (LRG_CONTAINER (box), LRG_WIDGET (child));
	g_object_unref (child);
	return child;
}

static LrgWidget *
new_row (gpointer     box,
         const gchar *text)
{
	LrgWidget *row = LRG_WIDGET (lrg_hbox_new ());

	lrg_container_set_spacing (LRG_CONTAINER (row), 6.0f);
	add_to (box, row);
	if (text != NULL)
	{
		LrgWidget *l = add_to (row, lrg_label_new (text));

		lrg_widget_set_valign (l, LRG_ALIGN_CENTER);
		lrg_widget_set_min_size (l, 74.0f, 0.0f);
	}
	return row;
}

static gpointer
fill (gpointer     row,
      gpointer     widget,
      const gchar *name)
{
	lrg_widget_set_name (LRG_WIDGET (widget), name);
	lrg_widget_set_fill_weight (LRG_WIDGET (widget), 1.0f);
	return add_to (row, widget);
}

static LrgWidget *
custom (gpointer                    box,
        const gchar                *name,
        const LrgCustomWidgetFuncs *funcs,
        gpointer                    self)
{
	LrgWidget *widget = add_to (box, lrg_custom_widget_new ());

	lrg_widget_set_name (widget, name);
	lrg_custom_widget_set_funcs (LRG_CUSTOM_WIDGET (widget), funcs, self, NULL);
	return widget;
}

/* Words that explain, broken into lines. */
static gpointer
muted (LrgEditorAirPanel *self,
       gpointer           box,
       const gchar       *name,
       const gchar       *text)
{
	static const LrgCustomWidgetFuncs note_funcs = { note_measure, note_paint, NULL, NULL, { NULL } };
	LrgWidget                        *widget = custom (box, name, &note_funcs, self);

	note_set (widget, text);
	return widget;
}

/* what things are made of beyond sound, and the switches of all that goes by it */
static void
on_bench (LrgWidget *chip,
          gpointer   user_data)
{
	LrgEditorAirPanel *self = user_data;

	if (self->app != NULL)
		editor_bench_panel_open (self->app, LRG_EDITOR_BENCH_PAGE_TESTS, NULL);
}

static void
build_pages (LrgEditorAirPanel *self,
             gpointer           content)
{
	static const LrgCustomWidgetFuncs list_funcs = { list_measure, list_paint, NULL, list_event, { NULL } };
	static const LrgCustomWidgetFuncs spectrum_funcs = { spectrum_measure, spectrum_paint, NULL, NULL, { NULL } };
	static const LrgCustomWidgetFuncs legend_funcs = { legend_measure, legend_paint, NULL, NULL, { NULL } };
	static const gchar *const overlays[] = { "Parts", "Rooms", "Openings", "Walls", "Ways", "Slice" };
	const gchar *const       *names;
	LrgWidget                *row;
	guint                     i;

	for (i = 0; i < N_PAGES; i++)
	{
		self->pages[i] = add_to (content, lrg_vbox_new ());
		lrg_container_set_spacing (LRG_CONTAINER (self->pages[i]), 6.0f);
	}

	/* the level */
	self->summary = muted (self, self->pages[0], "air-summary", "");
	self->level_row = LRG_WIDGET (lrg_vbox_new ());
	lrg_container_set_spacing (LRG_CONTAINER (self->level_row), 6.0f);
	add_to (self->pages[0], self->level_row);
	row = new_row (self->level_row, "Quality");
	self->quality = fill (row, lrg_combo_box_new (), "air-quality");
	{
		g_autoptr(GEnumClass) klass = g_type_class_ref (LRG_TYPE_AIR_QUALITY);

		for (i = 0; i < klass->n_values; i++)
			lrg_combo_box_append (self->quality, klass->values[i].value_nick);
	}
	row = new_row (self->level_row, "Budget, ms");
	self->budget = fill (row, lrg_spin_box_new_with_range (0.0, 1000.0, 0.5), "air-budget");
	lrg_spin_box_set_digits (self->budget, 1);
	row = new_row (self->pages[0], NULL);
	add_to (row, editor_chip_new ("air-breathe", LRG_ICON_STAR, "Make This Level Breathe", on_breathe, self));
	self->costs.widget = custom (self->pages[0], "air-costs", &list_funcs, self);

	/* rooms; the chips say what the viewport shows */
	row = new_row (self->pages[1], NULL);
	for (i = 0; i < 4; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("air-overlay-%u", i);

		self->overlay_chips[i] = add_to (row, editor_chip_new (name, LRG_ICON_NONE, overlays[i], on_overlay, self));
	}
	self->rooms.widget = custom (self->pages[1], "air-rooms", &list_funcs, self);
	(void) muted (self, self->pages[1], "air-openings-title", "Openings");
	self->openings.widget = custom (self->pages[1], "air-openings", &list_funcs, self);

	/* materials */
	row = new_row (self->pages[2], "Material");
	self->material = fill (row, lrg_combo_box_new (), "air-material");
	names = lrg_air_material_list_presets ();
	for (i = 0; names[i] != NULL; i++)
		lrg_combo_box_append (self->material, names[i]);
	row = new_row (self->pages[2], NULL);
	add_to (row, editor_chip_new ("air-bench", LRG_ICON_PLAY, "Test Bench for Materials", on_bench, self));
	(void) muted (self, self->pages[2], "air-spectrum-title", "Share of the sound it swallows, from 63 Hz to 8 kHz");
	self->spectrum = custom (self->pages[2], "air-spectrum", &spectrum_funcs, self);
	self->things.widget = custom (self->pages[2], "air-things", &list_funcs, self);

	/* sounds */
	row = new_row (self->pages[3], NULL);
	self->overlay_chips[4] = add_to (row, editor_chip_new ("air-overlay-4", LRG_ICON_EYE, overlays[4], on_overlay, self));
	(void) muted (self, self->pages[3], "air-sounds-title",
	              "The shortest way of each sound to the listener, or to the camera when the level has none, and what it loses at 500 Hz and 4 kHz; without echoes and the room.");
	self->sounds.widget = custom (self->pages[3], "air-sounds", &list_funcs, self);

	/* a slice */
	row = new_row (self->pages[4], NULL);
	self->overlay_chips[5] = add_to (row, editor_chip_new ("air-overlay-5", LRG_ICON_EYE, overlays[5], on_overlay, self));
	self->arrows_chip = add_to (row, editor_chip_new ("air-arrows", LRG_ICON_ARROW_RIGHT, "Arrows", on_arrows, self));
	self->hold_chip = add_to (row, editor_chip_new ("air-hold", LRG_ICON_NONE, "Hold Colours", on_hold, self));
	row = new_row (self->pages[4], "Show");
	self->quantity_box = fill (row, lrg_combo_box_new (), "air-quantity");
	lrg_combo_box_append (self->quantity_box, "Pressure");
	lrg_combo_box_append (self->quantity_box, "Wind");
	lrg_combo_box_append (self->quantity_box, "Temperature");
	lrg_combo_box_append (self->quantity_box, "Smoke");
	lrg_combo_box_append (self->quantity_box, "Gas");
	self->species_box = fill (row, lrg_combo_box_new (), "air-species");
	{
		g_autoptr(GEnumClass) klass = g_type_class_ref (LRG_TYPE_AIR_SPECIES);

		for (i = 0; i < klass->n_values; i++)
			lrg_combo_box_append (self->species_box, klass->values[i].value_nick);
	}
	row = new_row (self->pages[4], "Cut");
	self->axis_box = fill (row, lrg_combo_box_new (), "air-axis");
	lrg_combo_box_append (self->axis_box, "Floor plan, at y");
	lrg_combo_box_append (self->axis_box, "From the front, at z");
	lrg_combo_box_append (self->axis_box, "From the side, at x");
	self->at_box = fill (row, lrg_spin_box_new_with_range (-10000.0, 10000.0, 0.1), "air-at");
	lrg_spin_box_set_digits (self->at_box, 2);
	self->legend = custom (self->pages[4], "air-legend", &legend_funcs, self);
	self->slice_hint = muted (self, self->pages[4], "air-slice-hint", "Play the level to see its air move.");

	/* baking */
	row = new_row (self->pages[5], "Cells");
	self->bake_cells = fill (row, lrg_combo_box_new (), "air-bake-cells");
	lrg_combo_box_append (self->bake_cells, "of the level: waves to 450 Hz, slow");
	lrg_combo_box_append (self->bake_cells, "twice as large: to 230 Hz");
	lrg_combo_box_append (self->bake_cells, "four times: to 110 Hz, a first try");
	lrg_combo_box_set_selected (self->bake_cells, 1);
	row = new_row (self->pages[5], "Seconds");
	self->bake_seconds = fill (row, lrg_spin_box_new_with_range (0.1, 5.0, 0.1), "air-bake-seconds");
	lrg_spin_box_set_digits (self->bake_seconds, 1);
	lrg_spin_box_set_value (self->bake_seconds, 0.8);
	row = new_row (self->pages[5], "File");
	self->bake_output = fill (row, lrg_text_input_new_with_placeholder ("beside the level (.rair)"), "air-bake-output");
	row = new_row (self->pages[5], NULL);
	self->bake_chip = add_to (row, editor_chip_new ("air-bake", LRG_ICON_PLAY, "Bake", on_bake, self));
	self->bake_bar = add_to (self->pages[5], lrg_progress_bar_new ());
	lrg_widget_set_name (LRG_WIDGET (self->bake_bar), "air-bake-progress");
	lrg_progress_bar_set_max (self->bake_bar, 1.0);
	self->bake_status = muted (self, self->pages[5], "air-bake-status", "");

	/* what is wrong */
	row = new_row (self->pages[6], NULL);
	add_to (row, editor_chip_new ("air-check", LRG_ICON_REFRESH, "Look Again", on_check, self));
	self->findings.widget = custom (self->pages[6], "air-findings", &list_funcs, self);
}

LrgEditorAirPanel *
lrg_editor_air_panel_new (LrgEditorApp *app)
{
	static const struct { const gchar *id; const gchar *label; LrgEditorAirOverlay flag; } toggles[] = {
		{ "air.overlay-parts", "Show Parts of the Air", LRG_EDITOR_AIR_OVERLAY_PARTS },
		{ "air.overlay-rooms", "Show Rooms", LRG_EDITOR_AIR_OVERLAY_ROOMS },
		{ "air.overlay-openings", "Show Openings", LRG_EDITOR_AIR_OVERLAY_OPENINGS },
		{ "air.overlay-walls", "Show Walls the Air Sees", LRG_EDITOR_AIR_OVERLAY_WALLS },
		{ "air.overlay-ways", "Show Ways of Sounds", LRG_EDITOR_AIR_OVERLAY_WAYS },
		{ "air.overlay-slice", "Show the Slice of the Air", LRG_EDITOR_AIR_OVERLAY_SLICE }
	};
	const LrgInsets    pad = { 8.0f, 6.0f, 8.0f, 4.0f };
	LrgEditorAirPanel *self;
	LrgEditorActions  *actions;
	LrgWidget         *content;
	guint              i;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);

	self = g_object_new (LRG_TYPE_EDITOR_AIR_PANEL, NULL);
	lrg_widget_set_name (LRG_WIDGET (self), "air-panel");
	g_set_weak_pointer (&self->app, app);
	g_object_set_data (G_OBJECT (app), PANEL_KEY, self);

	self->top = LRG_WIDGET (lrg_vbox_new ());
	lrg_container_set_spacing (LRG_CONTAINER (self->top), 4.0f);
	lrg_widget_set_margin (self->top, &pad);
	for (i = 0; i < N_PAGES; i++)
	{
		g_autofree gchar *name = g_strconcat ("air-page-", page_names[i], NULL);

		/* a side panel is not wide enough for seven */
		if (i == 0 || i == 4)
		{
			self->header = new_row (self->top, NULL);
			lrg_container_set_spacing (LRG_CONTAINER (self->header), 2.0f);
		}
		self->page_chips[i] = add_to (self->header, editor_chip_new (name, LRG_ICON_NONE, page_labels[i], on_page, self));
	}
	self->working = muted (self, self->top, "air-working", "");
	lrg_container_add_child (LRG_CONTAINER (self), self->top);
	g_object_unref (self->top);

	content = LRG_WIDGET (lrg_vbox_new ());
	lrg_widget_set_margin (content, &pad);
	build_pages (self, content);
	self->scroll = LRG_WIDGET (lrg_scroll_box_new ());
	lrg_scroll_box_set_child (LRG_SCROLL_BOX (self->scroll), content);
	g_object_unref (content);
	lrg_container_add_child (LRG_CONTAINER (self), self->scroll);
	g_object_unref (self->scroll);
	g_signal_connect (self->quality, "changed", G_CALLBACK (on_quality), self);
	g_signal_connect (self->budget, "value-changed", G_CALLBACK (on_budget), self);
	g_signal_connect (self->material, "changed", G_CALLBACK (on_material), self);
	g_signal_connect (self->quantity_box, "changed", G_CALLBACK (on_slice_box), self);
	g_signal_connect (self->species_box, "changed", G_CALLBACK (on_slice_box), self);
	g_signal_connect (self->axis_box, "changed", G_CALLBACK (on_slice_box), self);
	g_signal_connect (self->at_box, "value-changed", G_CALLBACK (on_slice_at), self);

	if (app->renderer != NULL && lrg_editor_scene_renderer_get_runtime_renderer (app->renderer) != NULL)
	{
		g_set_weak_pointer (&self->runtime, lrg_editor_scene_renderer_get_runtime_renderer (app->renderer));
		self->overlay_id = g_signal_connect (self->runtime, "draw-overlay", G_CALLBACK (on_runtime_draw_overlay), self);
	}

	actions = lrg_editor_app_get_actions (app);
	lrg_editor_actions_add (actions, "air.show", "Air Panel", "View", NULL, a_show, NULL, NULL, self);
	lrg_editor_actions_add (actions, "air.breathe", "Make This Level Breathe", "Level", NULL, a_breathe, NULL, NULL, self);
	lrg_editor_actions_add (actions, "air.check", "Check the Air", "Level", NULL, a_check, NULL, NULL, self);
	lrg_editor_actions_add (actions, "air.bake", "Bake the Air", "Level", NULL, a_bake, en_idle, NULL, self);
	lrg_editor_actions_add (actions, "air.cancel-bake", "Cancel the Bake of the Air", "Level", NULL, a_cancel, en_baking, NULL, self);
	for (i = 0; i < G_N_ELEMENTS (toggles); i++)
	{
		Toggle *t = g_new0 (Toggle, 1);

		t->panel = self;
		t->flag = toggles[i].flag;
		/* owned by the panel */
		g_object_set_data_full (G_OBJECT (self), toggles[i].id, t, g_free);
		lrg_editor_actions_add (actions, toggles[i].id, toggles[i].label, "View", NULL, a_overlay, NULL, overlay_checked, t);
	}
	if (app->server != NULL)
	{
		lrg_editor_server_register_method (app->server, "air.show", m_show, app, NULL);
		lrg_editor_server_register_method (app->server, "air.slice", m_slice, app, NULL);
	}
	sync_widgets (self);
	return self;
}

LrgEditorAirPanel *
lrg_editor_air_panel_find (LrgEditorApp *app)
{
	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);
	return g_object_get_data (G_OBJECT (app), PANEL_KEY);
}
