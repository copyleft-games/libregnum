/* lrg-input-steam-controller.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Valve controllers through the Linux kernel's hid-steam evdev devices.
 *
 * Layout of this file:
 *   - the evdev code tables of hid-steam (Linux 7.3), per controller kind
 *   - per-pad state and how events update it
 *   - discovery in sysfs (class/input/inputN) and the slot bookkeeping
 *   - the LrgInput vfuncs and the public API
 *
 * The code tables follow drivers/hid/hid-steam.c: every kind reports the
 * face buttons, bumpers, View/Steam/Menu, the d-pad and the stick clicks
 * on the usual BTN_ codes, the triggers' analog travel on ABS_HAT2Y (left)
 * and ABS_HAT2X (right), the left trackpad on ABS_HAT0X/Y, and the back
 * grips on BTN_GRIPL/BTN_GRIPR (plus BTN_GRIPL2/BTN_GRIPR2 for the lower
 * pair).  They differ where the hardware does:
 *
 *   - 2015 Steam Controller: one stick (ABS_X/Y).  The right trackpad is
 *     on ABS_RX/RY, its click on BTN_THUMBR; BTN_THUMB and BTN_THUMB2 mean
 *     "left / right pad touched".  Triggers run 0..255.  No force feedback.
 *   - Steam Deck and 2026 Steam Controller: two sticks (ABS_X/Y, ABS_RX/RY),
 *     the right trackpad on ABS_HAT1X/Y, pad clicks on BTN_THUMB and
 *     BTN_THUMB2, BTN_BASE for the "..." button.  Triggers run 0..32767.
 *     The pads report no touch: the kernel zeroes a position when the thumb
 *     lifts.
 *
 * Every kind has a "Motion Sensors" sibling device: the accelerometer on
 * ABS_X/Y/Z (16384 per g), the gyro on ABS_RX/RY/RZ (16 per degree per
 * second), and MSC_TIMESTAMP in microseconds.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_INPUT
#include "../lrg-log.h"

#include "lrg-input-steam-controller.h"
#include "lrg-controller-rumble.h"

#ifdef __linux__
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>

/* The grip buttons are newer than the kernel headers of some systems
 * (Ubuntu 24.04 among them).  Their numbers are kernel ABI, and the kernel
 * that runs is what sends them, not the one whose headers built this. */
#ifndef BTN_GRIPL
#define BTN_GRIPL  0x224
#define BTN_GRIPR  0x225
#define BTN_GRIPL2 0x226
#define BTN_GRIPR2 0x227
#endif
#endif

/* ==========================================================================
 * Constants
 * ========================================================================== */

#define DEFAULT_DEAD_ZONE        (0.1f)
#define DEFAULT_RESCAN_INTERVAL  (1.0)

/* a trigger counts as held past a quarter of its travel */
#define TRIGGER_THRESHOLD        (0.25f)

/* the absolute axes tracked per device; ABS_HAT2Y is 0x15, ABS_RZ 0x05 */
#define N_ABS                    (0x18)

/* events drained per read() call */
#define READ_BATCH               (64)

/*
 * State bits.  The first ones are LrgControllerControl values (the standard
 * buttons equal GrlGamepadButton, so a raylib button indexes them too); the
 * private ones above 32 hold what the kernel reports that is not a control
 * of its own.
 */
#define BIT_TL2_CLICK            (40)  /* left trigger fully pulled */
#define BIT_TR2_CLICK            (41)  /* right trigger fully pulled */
#define BIT_LPAD_TOUCH           (42)  /* 2015: thumb on the left pad */
#define BIT_RPAD_TOUCH           (43)  /* 2015: thumb on the right pad */

#define BIT(n) (G_GUINT64_CONSTANT (1) << (n))

/* the axis numbers this file uses, for builds without linux/input.h */
#define AXIS_X      (0x00)
#define AXIS_Y      (0x01)
#define AXIS_Z      (0x02)
#define AXIS_RX     (0x03)
#define AXIS_RY     (0x04)
#define AXIS_RZ     (0x05)
#define AXIS_HAT0X  (0x10)
#define AXIS_HAT0Y  (0x11)
#define AXIS_HAT1X  (0x12)
#define AXIS_HAT1Y  (0x13)
#define AXIS_HAT2X  (0x14)
#define AXIS_HAT2Y  (0x15)

/* ==========================================================================
 * Controller kinds
 * ========================================================================== */

typedef enum
{
	KIND_NONE,
	KIND_2015,      /* 0x1102 wired, 0x1142 wireless dongle */
	KIND_DECK,      /* 0x1205 */
	KIND_2026       /* 0x1302 .. 0x1305 */
} SteamKind;

/* the hid-steam product ids this source opens */
static SteamKind
kind_from_product (guint16 product)
{
	switch (product)
	{
	case 0x1102: case 0x1142:
		return KIND_2015;
	case 0x1205:
		return KIND_DECK;
	case 0x1302: case 0x1303: case 0x1304: case 0x1305:
		return KIND_2026;
	default:
		return KIND_NONE;
	}
}

/* one axis's range as the kernel declares it (input_set_abs_params) */
typedef struct
{
	gint32 min;
	gint32 max;
	gint32 res;
} AbsRange;

#ifdef __linux__
/*
 * default_range:
 *
 * The ranges hid-steam declares, used when EVIOCGABS is not available (a
 * test's fake node).  @sensors selects the motion device's table.
 */
static AbsRange
default_range (SteamKind kind,
               gboolean  sensors,
               guint     code)
{
	AbsRange range;

	range.min = -32767;
	range.max = 32767;
	range.res = 0;

	if (sensors)
	{
		/* accelerometer 16384 per g, gyro 16 per degree per second */
		range.min = -32768;
		range.max = 32768;
		if (code == AXIS_X || code == AXIS_Y || code == AXIS_Z)
			range.res = 16384;
		else
			range.res = 16;
		return range;
	}

	/* the triggers: 0..255 on the 2015 pad, 0..32767 on the newer ones */
	if (code == AXIS_HAT2X || code == AXIS_HAT2Y)
	{
		range.min = 0;
		range.max = kind == KIND_2015 ? 255 : 32767;
	}

	return range;
}
#endif /* __linux__ */

/* ==========================================================================
 * Key tables
 * ========================================================================== */

typedef struct
{
	guint16 code;
	guint8  bit;
} KeyMap;

#ifdef __linux__

/* what every kind reports the same way */
static const KeyMap keys_common[] = {
	{ BTN_A,          LRG_CONTROLLER_CONTROL_FACE_SOUTH },
	{ BTN_B,          LRG_CONTROLLER_CONTROL_FACE_EAST },
	{ BTN_X,          LRG_CONTROLLER_CONTROL_FACE_WEST },
	{ BTN_Y,          LRG_CONTROLLER_CONTROL_FACE_NORTH },
	{ BTN_TL,         LRG_CONTROLLER_CONTROL_LEFT_BUMPER },
	{ BTN_TR,         LRG_CONTROLLER_CONTROL_RIGHT_BUMPER },
	{ BTN_TL2,        BIT_TL2_CLICK },
	{ BTN_TR2,        BIT_TR2_CLICK },
	{ BTN_SELECT,     LRG_CONTROLLER_CONTROL_VIEW },
	{ BTN_MODE,       LRG_CONTROLLER_CONTROL_GUIDE },
	{ BTN_START,      LRG_CONTROLLER_CONTROL_MENU },
	{ BTN_THUMBL,     LRG_CONTROLLER_CONTROL_LEFT_STICK_CLICK },
	{ BTN_THUMBR,     LRG_CONTROLLER_CONTROL_RIGHT_STICK_CLICK },
	{ BTN_DPAD_UP,    LRG_CONTROLLER_CONTROL_DPAD_UP },
	{ BTN_DPAD_RIGHT, LRG_CONTROLLER_CONTROL_DPAD_RIGHT },
	{ BTN_DPAD_DOWN,  LRG_CONTROLLER_CONTROL_DPAD_DOWN },
	{ BTN_DPAD_LEFT,  LRG_CONTROLLER_CONTROL_DPAD_LEFT },
	{ BTN_GRIPL,      LRG_CONTROLLER_CONTROL_BACK_LEFT_UPPER },
	{ BTN_GRIPR,      LRG_CONTROLLER_CONTROL_BACK_RIGHT_UPPER },
	{ BTN_GRIPL2,     LRG_CONTROLLER_CONTROL_BACK_LEFT_LOWER },
	{ BTN_GRIPR2,     LRG_CONTROLLER_CONTROL_BACK_RIGHT_LOWER },
	{ BTN_BASE,       LRG_CONTROLLER_CONTROL_QUICK_ACCESS }
};

/* 2015: BTN_THUMB / BTN_THUMB2 are "pad touched" */
static const KeyMap keys_2015[] = {
	{ BTN_THUMB,      BIT_LPAD_TOUCH },
	{ BTN_THUMB2,     BIT_RPAD_TOUCH }
};

/* Deck and 2026: BTN_THUMB / BTN_THUMB2 are the pad clicks */
static const KeyMap keys_newer[] = {
	{ BTN_THUMB,      LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD_CLICK },
	{ BTN_THUMB2,     LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD_CLICK }
};

/* the state bit of key @code on @kind, -1 when it is not one we track */
static gint
key_bit (SteamKind kind,
         guint     code)
{
	const KeyMap *table;
	guint n;
	guint i;

	for (i = 0; i < G_N_ELEMENTS (keys_common); i++)
	{
		if (keys_common[i].code == code)
			return keys_common[i].bit;
	}

	table = kind == KIND_2015 ? keys_2015 : keys_newer;
	n = kind == KIND_2015 ? G_N_ELEMENTS (keys_2015) : G_N_ELEMENTS (keys_newer);
	for (i = 0; i < n; i++)
	{
		if (table[i].code == code)
			return table[i].bit;
	}

	return -1;
}

#endif /* __linux__ */

/* ==========================================================================
 * Pad state
 * ========================================================================== */

typedef struct
{
	gboolean             connected;
	SteamKind            kind;
	LrgControllerFamily  family;
	gchar               *name;          /* the kernel's device name */
	guint16              vendor;
	guint16              product;
	gchar               *pad_node;      /* /dev/input/eventN */
	gchar               *sensors_node;  /* NULL without motion sensors */
	gint                 pad_fd;        /* -1 while closed */
	gint                 sensors_fd;

	guint64              down;          /* state bits held now */
	guint64              prev_down;     /* ... as of the poll before */

	gint32               abs[N_ABS];    /* the gamepad's axes */
	AbsRange             range[N_ABS];
	gint32               sensor_abs[N_ABS];
	AbsRange             sensor_range[N_ABS];

	gint64               timestamp_us;  /* the motion clock, unwrapped */
	guint32              last_raw_ts;
	gboolean             have_ts;

	gboolean             pad_dropping;  /* SYN_DROPPED: skip to SYN_REPORT */
	gboolean             sensors_dropping;

	LrgControllerRumble *rumble;        /* made on the first rumble */
} Pad;

struct _LrgInputSteamController
{
	LrgInput parent_instance;

	gchar      *sysfs_root;
	gchar      *dev_root;
	gfloat      dead_zone;
	gdouble     rescan_interval;
	gint64      last_scan_us;     /* 0: never scanned */
	GHashTable *failed_nodes;     /* nodes that would not open: node -> TRUE */
	Pad         pads[LRG_INPUT_STEAM_CONTROLLER_MAX_PADS];
};

G_DEFINE_FINAL_TYPE (LrgInputSteamController, lrg_input_steam_controller, LRG_TYPE_INPUT)

enum {
	PROP_0,
	PROP_DEAD_ZONE,
	PROP_RESCAN_INTERVAL,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* the pad in slot @pad when it is connected, else NULL */
static Pad *
connected_pad (LrgInputSteamController *self,
               gint                     pad)
{
	if (pad < 0 || pad >= LRG_INPUT_STEAM_CONTROLLER_MAX_PADS)
		return NULL;

	return self->pads[pad].connected ? &self->pads[pad] : NULL;
}

/* closes a pad's nodes and empties its slot */
static void
pad_clear (Pad *pad)
{
#ifdef __linux__
	if (pad->pad_fd >= 0)
		close (pad->pad_fd);
	if (pad->sensors_fd >= 0)
		close (pad->sensors_fd);
#endif
	g_clear_object (&pad->rumble);
	g_clear_pointer (&pad->name, g_free);
	g_clear_pointer (&pad->pad_node, g_free);
	g_clear_pointer (&pad->sensors_node, g_free);

	memset (pad, 0, sizeof (Pad));
	pad->pad_fd = -1;
	pad->sensors_fd = -1;
	pad->family = LRG_CONTROLLER_FAMILY_UNKNOWN;
}

/* an axis scaled to -1..1 by the larger end of its range */
static gfloat
axis_unit (const Pad *pad,
           guint      code)
{
	gint32 span;
	gfloat value;

	span = MAX (ABS (pad->range[code].min), ABS (pad->range[code].max));
	if (span == 0)
		return 0.0f;

	value = (gfloat)pad->abs[code] / (gfloat)span;
	return CLAMP (value, -1.0f, 1.0f);
}

/* a trigger axis scaled to 0..1 over its range */
static gfloat
trigger_unit (const Pad *pad,
              guint      code)
{
	gint32 span;
	gfloat value;

	span = pad->range[code].max - pad->range[code].min;
	if (span <= 0)
		return 0.0f;

	value = (gfloat)(pad->abs[code] - pad->range[code].min) / (gfloat)span;
	return CLAMP (value, 0.0f, 1.0f);
}

/*
 * pad_derive:
 *
 * Bits that follow from others, worked out once per poll so pressed and
 * released edges work for them too: the trigger "buttons" (past a quarter
 * of the travel, or the kernel's full-pull click) and, on the 2015 pad,
 * the right trackpad click (the kernel reports it as the right stick
 * click, since that pad stands in for a stick).
 */
static void
pad_derive (Pad *pad)
{
	gboolean left;
	gboolean right;

	left = trigger_unit (pad, AXIS_HAT2Y) > TRIGGER_THRESHOLD || (pad->down & BIT (BIT_TL2_CLICK)) != 0;
	right = trigger_unit (pad, AXIS_HAT2X) > TRIGGER_THRESHOLD || (pad->down & BIT (BIT_TR2_CLICK)) != 0;

	pad->down &= ~(BIT (LRG_CONTROLLER_CONTROL_LEFT_TRIGGER) | BIT (LRG_CONTROLLER_CONTROL_RIGHT_TRIGGER));
	if (left)
		pad->down |= BIT (LRG_CONTROLLER_CONTROL_LEFT_TRIGGER);
	if (right)
		pad->down |= BIT (LRG_CONTROLLER_CONTROL_RIGHT_TRIGGER);

	if (pad->kind == KIND_2015)
	{
		pad->down &= ~BIT (LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD_CLICK);
		if ((pad->down & BIT (LRG_CONTROLLER_CONTROL_RIGHT_STICK_CLICK)) != 0)
			pad->down |= BIT (LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD_CLICK);
	}
}

/* ==========================================================================
 * Event handling (Linux)
 * ========================================================================== */

#ifdef __linux__

/*
 * read_abs_ranges:
 *
 * Asks the kernel for each tracked axis's range; keeps the hid-steam
 * default where it cannot (not an evdev node) or where the kernel gives no
 * resolution.
 */
static void
read_abs_ranges (gint       fd,
                 SteamKind  kind,
                 gboolean   sensors,
                 AbsRange  *ranges)
{
	guint code;

	for (code = 0; code < N_ABS; code++)
	{
		struct input_absinfo info;

		ranges[code] = default_range (kind, sensors, code);

		memset (&info, 0, sizeof (info));
		if (fd < 0 || ioctl (fd, EVIOCGABS (code), &info) < 0)
			continue;
		if (info.minimum == 0 && info.maximum == 0)
			continue;

		ranges[code].min = info.minimum;
		ranges[code].max = info.maximum;
		if (info.resolution > 0)
			ranges[code].res = info.resolution;
	}
}

/*
 * pad_resync:
 *
 * After SYN_DROPPED the queued events are lost: read the device's current
 * keys and axes back with EVIOCGKEY / EVIOCGABS.  When that fails (a fake
 * node in a test), release everything instead of leaving a button stuck.
 */
static void
pad_resync (Pad      *pad,
            gboolean  sensors)
{
	unsigned long keys[(KEY_CNT + 8 * sizeof (unsigned long) - 1) / (8 * sizeof (unsigned long))];
	gint fd;
	guint code;

	fd = sensors ? pad->sensors_fd : pad->pad_fd;

	/* chunk 1: the axes */
	for (code = 0; code < N_ABS; code++)
	{
		struct input_absinfo info;
		gint32 *values;

		values = sensors ? pad->sensor_abs : pad->abs;
		memset (&info, 0, sizeof (info));
		if (ioctl (fd, EVIOCGABS (code), &info) < 0)
			values[code] = 0;
		else
			values[code] = info.value;
	}

	if (sensors)
		return;

	/* chunk 2: the keys, rebuilt from the kernel's key bitmap */
	memset (keys, 0, sizeof (keys));
	pad->down = 0;
	if (ioctl (fd, EVIOCGKEY (sizeof (keys)), keys) < 0)
		return;

	for (code = 0; code < KEY_CNT; code++)
	{
		gint bit;

		if ((keys[code / (8 * sizeof (unsigned long))] & (1ul << (code % (8 * sizeof (unsigned long))))) == 0)
			continue;

		bit = key_bit (pad->kind, code);
		if (bit >= 0)
			pad->down |= BIT (bit);
	}
}

/* one event of the gamepad node */
static void
pad_handle_event (Pad                      *pad,
                  const struct input_event *ev)
{
	gint bit;

	/* chunk 1: after SYN_DROPPED, skip to the next report, then resync */
	if (ev->type == EV_SYN)
	{
		if (ev->code == SYN_DROPPED)
		{
			pad->pad_dropping = TRUE;
		}
		else if (ev->code == SYN_REPORT && pad->pad_dropping)
		{
			pad->pad_dropping = FALSE;
			pad_resync (pad, FALSE);
		}
		return;
	}

	if (pad->pad_dropping)
		return;

	/* chunk 2: keys and axes */
	if (ev->type == EV_KEY)
	{
		bit = key_bit (pad->kind, ev->code);
		if (bit < 0)
			return;

		if (ev->value != 0)
			pad->down |= BIT (bit);
		else
			pad->down &= ~BIT (bit);
	}
	else if (ev->type == EV_ABS && ev->code < N_ABS)
	{
		pad->abs[ev->code] = ev->value;
	}
}

/* one event of the motion sensors node */
static void
sensors_handle_event (Pad                      *pad,
                      const struct input_event *ev)
{
	if (ev->type == EV_SYN)
	{
		if (ev->code == SYN_DROPPED)
		{
			pad->sensors_dropping = TRUE;
		}
		else if (ev->code == SYN_REPORT && pad->sensors_dropping)
		{
			pad->sensors_dropping = FALSE;
			pad_resync (pad, TRUE);
		}
		return;
	}

	if (pad->sensors_dropping)
		return;

	if (ev->type == EV_ABS && ev->code < N_ABS)
	{
		pad->sensor_abs[ev->code] = ev->value;
	}
	else if (ev->type == EV_MSC && ev->code == MSC_TIMESTAMP)
	{
		guint32 raw;

		/* a 32-bit microsecond clock: add the (wrapping) difference */
		raw = (guint32)ev->value;
		if (pad->have_ts)
			pad->timestamp_us += (gint64)(guint32)(raw - pad->last_raw_ts);
		else
			pad->timestamp_us = (gint64)raw;
		pad->last_raw_ts = raw;
		pad->have_ts = TRUE;
	}
}

/*
 * drain:
 *
 * Reads every queued event of @fd.  Returns FALSE when the device is gone
 * (ENODEV: unplugged), TRUE otherwise (EAGAIN: nothing more for now; 0: a
 * plain file at its end, in tests).
 */
static gboolean
drain (Pad      *pad,
       gint      fd,
       gboolean  sensors)
{
	struct input_event events[READ_BATCH];

	for (;;)
	{
		gssize got;
		gssize i;
		gssize n;

		got = read (fd, events, sizeof (events));
		if (got < 0)
		{
			if (errno == EINTR)
				continue;
			return errno != ENODEV;
		}
		if (got == 0)
			return TRUE;

		n = got / (gssize)sizeof (struct input_event);
		for (i = 0; i < n; i++)
		{
			if (sensors)
				sensors_handle_event (pad, &events[i]);
			else
				pad_handle_event (pad, &events[i]);
		}

		if (got < (gssize)sizeof (events))
			return TRUE;
	}
}

#endif /* __linux__ */

/* ==========================================================================
 * Discovery
 * ========================================================================== */

/* one Valve input device found in sysfs */
typedef struct
{
	gchar    *name;
	gchar    *phys;
	gchar    *node;      /* dev_root/eventN */
	guint16   vendor;
	guint16   product;
	gboolean  sensors;   /* the motion sensors device */
} Found;

static void
found_free (gpointer data)
{
	Found *found = data;

	g_free (found->name);
	g_free (found->phys);
	g_free (found->node);
	g_free (found);
}

/* first line of a small sysfs file, stripped; NULL when unreadable */
static gchar *
read_line (const gchar *dir,
           const gchar *file,
           const gchar *sub)
{
	g_autofree gchar *path = NULL;
	g_autofree gchar *contents = NULL;
	gchar *newline;

	path = sub != NULL ? g_build_filename (dir, sub, file, NULL)
	                   : g_build_filename (dir, file, NULL);
	if (!g_file_get_contents (path, &contents, NULL, NULL))
		return NULL;

	newline = strchr (contents, '\n');
	if (newline != NULL)
		*newline = '\0';
	g_strstrip (contents);

	return g_steal_pointer (&contents);
}

/* a sysfs hex id ("28de"), 0 when missing */
static guint16
read_id (const gchar *dir,
         const gchar *file)
{
	g_autofree gchar *text = NULL;
	guint64 value;

	text = read_line (dir, file, "id");
	if (text == NULL || !g_ascii_string_to_unsigned (text, 16, 0, 0xffff, &value, NULL))
		return 0;

	return (guint16)value;
}

/*
 * has_accelerometer_prop:
 *
 * Whether the "properties" bitmap (long words, most significant first) has
 * INPUT_PROP_ACCELEROMETER (bit 6): the motion sensors device does.
 */
static gboolean
has_accelerometer_prop (const gchar *dir)
{
	g_autofree gchar *text = NULL;
	g_auto(GStrv) words = NULL;
	guint n;
	guint64 word;

	text = read_line (dir, "properties", NULL);
	if (text == NULL)
		return FALSE;

	words = g_strsplit_set (text, " \t", -1);
	n = g_strv_length (words);
	if (n == 0 || !g_ascii_string_to_unsigned (words[n - 1], 16, 0, G_MAXUINT64, &word, NULL))
		return FALSE;

	return (word & (G_GUINT64_CONSTANT (1) << 6)) != 0;
}

/*
 * scan_devices:
 *
 * Walks @sysfs_root/class/input/input*: keeps Valve devices with a pad id
 * this source knows and an eventN child, gamepads and sensors alike.
 */
static GPtrArray *
scan_devices (const gchar *sysfs_root,
              const gchar *dev_root)
{
	g_autofree gchar *input_dir = NULL;
	g_autoptr(GDir) dir = NULL;
	GPtrArray *found;
	const gchar *entry;

	found = g_ptr_array_new_with_free_func (found_free);

	input_dir = g_build_filename (sysfs_root, "class", "input", NULL);
	dir = g_dir_open (input_dir, 0, NULL);
	if (dir == NULL)
		return found;

	while ((entry = g_dir_read_name (dir)) != NULL)
	{
		g_autofree gchar *device_dir = NULL;
		g_autoptr(GDir) children = NULL;
		g_autofree gchar *event = NULL;
		const gchar *child;
		Found *item;
		guint16 vendor;
		guint16 product;

		if (!g_str_has_prefix (entry, "input"))
			continue;

		/* chunk 1: Valve, and a pad this source reads */
		device_dir = g_build_filename (input_dir, entry, NULL);
		vendor = read_id (device_dir, "vendor");
		product = read_id (device_dir, "product");
		if (vendor != LRG_CONTROLLER_VENDOR_VALVE || kind_from_product (product) == KIND_NONE)
			continue;

		/* chunk 2: its eventN node */
		children = g_dir_open (device_dir, 0, NULL);
		if (children == NULL)
			continue;
		while ((child = g_dir_read_name (children)) != NULL)
		{
			if (g_str_has_prefix (child, "event"))
			{
				event = g_strdup (child);
				break;
			}
		}
		if (event == NULL)
			continue;

		/* chunk 3: what it is */
		item = g_new0 (Found, 1);
		item->name = read_line (device_dir, "name", NULL);
		item->phys = read_line (device_dir, "phys", NULL);
		item->node = g_build_filename (dev_root, event, NULL);
		item->vendor = vendor;
		item->product = product;
		item->sensors = has_accelerometer_prop (device_dir) ||
		                (item->name != NULL && g_str_has_suffix (item->name, "Motion Sensors"));
		g_ptr_array_add (found, item);
	}

	return found;
}

/* the sensors device that belongs to gamepad @pad: same physical path, or
 * (no phys in sysfs) the gamepad's name followed by " Motion Sensors" */
static Found *
find_sensors_for (GPtrArray   *found,
                  const Found *pad)
{
	guint i;

	for (i = 0; i < found->len; i++)
	{
		Found *item = g_ptr_array_index (found, i);

		if (!item->sensors || item->product != pad->product)
			continue;

		if (pad->phys != NULL && pad->phys[0] != '\0' && g_strcmp0 (item->phys, pad->phys) == 0)
			return item;
	}

	for (i = 0; i < found->len; i++)
	{
		Found *item = g_ptr_array_index (found, i);
		g_autofree gchar *expected = NULL;

		if (!item->sensors || item->product != pad->product)
			continue;

		expected = g_strdup_printf ("%s Motion Sensors", pad->name != NULL ? pad->name : "");
		if (g_strcmp0 (item->name, expected) == 0 && (item->phys == NULL || item->phys[0] == '\0'))
			return item;
	}

	return NULL;
}

/*
 * pad_open:
 *
 * Fills an empty slot from a found gamepad (and its sensors): opens the
 * nodes and reads the axis ranges.  FALSE when the gamepad node will not
 * open (no permission, not Linux).
 */
static gboolean
pad_open (Pad         *pad,
          const Found *item,
          const Found *sensors)
{
#ifdef __linux__
	gint fd;

	fd = open (item->node, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0)
		return FALSE;

	pad_clear (pad);
	pad->connected = TRUE;
	pad->kind = kind_from_product (item->product);
	pad->vendor = item->vendor;
	pad->product = item->product;
	pad->name = g_strdup (item->name != NULL ? item->name : "Steam Controller");
	pad->family = lrg_controller_family_detect (pad->name, pad->vendor, pad->product, FALSE);
	pad->pad_node = g_strdup (item->node);
	pad->pad_fd = fd;
	read_abs_ranges (fd, pad->kind, FALSE, pad->range);

	/* the motion sensors are optional: without permission the pad still works */
	if (sensors != NULL)
	{
		fd = open (sensors->node, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (fd >= 0)
		{
			pad->sensors_fd = fd;
			pad->sensors_node = g_strdup (sensors->node);
			read_abs_ranges (fd, pad->kind, TRUE, pad->sensor_range);
		}
		else
		{
			lrg_debug (LRG_LOG_DOMAIN_INPUT, "steam controller: cannot open %s: %s",
			           sensors->node, g_strerror (errno));
		}
	}

	return TRUE;
#else
	return FALSE;
#endif
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_input_steam_controller_finalize (GObject *object)
{
	LrgInputSteamController *self = LRG_INPUT_STEAM_CONTROLLER (object);
	gint i;

	for (i = 0; i < LRG_INPUT_STEAM_CONTROLLER_MAX_PADS; i++)
		pad_clear (&self->pads[i]);

	g_clear_pointer (&self->failed_nodes, g_hash_table_unref);
	g_clear_pointer (&self->sysfs_root, g_free);
	g_clear_pointer (&self->dev_root, g_free);

	G_OBJECT_CLASS (lrg_input_steam_controller_parent_class)->finalize (object);
}

static void
lrg_input_steam_controller_get_property (GObject    *object,
                                         guint       prop_id,
                                         GValue     *value,
                                         GParamSpec *pspec)
{
	LrgInputSteamController *self = LRG_INPUT_STEAM_CONTROLLER (object);

	switch (prop_id)
	{
	case PROP_DEAD_ZONE:
		g_value_set_float (value, self->dead_zone);
		break;
	case PROP_RESCAN_INTERVAL:
		g_value_set_double (value, self->rescan_interval);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_input_steam_controller_set_property (GObject      *object,
                                         guint         prop_id,
                                         const GValue *value,
                                         GParamSpec   *pspec)
{
	LrgInputSteamController *self = LRG_INPUT_STEAM_CONTROLLER (object);

	switch (prop_id)
	{
	case PROP_DEAD_ZONE:
		lrg_input_steam_controller_set_dead_zone (self, g_value_get_float (value));
		break;
	case PROP_RESCAN_INTERVAL:
		lrg_input_steam_controller_set_rescan_interval (self, g_value_get_double (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

/* ==========================================================================
 * LrgInput vfuncs
 * ========================================================================== */

/*
 * steam_poll:
 *
 * Once per frame: rescan when the interval is up, then for every pad keep
 * the last poll's bits for the edges, drain both nodes, and derive the
 * trigger and pad-click bits.  A pad whose node reports ENODEV is gone.
 */
static void
steam_poll (LrgInput *input)
{
	LrgInputSteamController *self = LRG_INPUT_STEAM_CONTROLLER (input);
	gint64 now;
	gint i;

	/* chunk 1: rescan on the first poll and then every interval */
	now = g_get_monotonic_time ();
	if (self->last_scan_us == 0 ||
	    (self->rescan_interval > 0.0 &&
	     (gdouble)(now - self->last_scan_us) >= self->rescan_interval * (gdouble)G_USEC_PER_SEC))
		lrg_input_steam_controller_rescan (self);

	/* chunk 2: the events of every pad */
	for (i = 0; i < LRG_INPUT_STEAM_CONTROLLER_MAX_PADS; i++)
	{
		Pad *pad = &self->pads[i];

		if (!pad->connected)
			continue;

		pad->prev_down = pad->down;

#ifdef __linux__
		if (!drain (pad, pad->pad_fd, FALSE))
		{
			lrg_debug (LRG_LOG_DOMAIN_INPUT, "steam controller: %s unplugged", pad->pad_node);
			pad_clear (pad);
			continue;
		}
		if (pad->sensors_fd >= 0 && !drain (pad, pad->sensors_fd, TRUE))
		{
			close (pad->sensors_fd);
			pad->sensors_fd = -1;
			g_clear_pointer (&pad->sensors_node, g_free);
		}
#endif

		pad_derive (pad);
	}
}

static gboolean
steam_is_gamepad_available (LrgInput *input,
                            gint      gamepad)
{
	return connected_pad (LRG_INPUT_STEAM_CONTROLLER (input), gamepad) != NULL;
}

/* a raylib button is a control of the same number; out of range is FALSE */
static gboolean
button_ok (GrlGamepadButton button)
{
	return (gint)button > 0 && (gint)button <= (gint)LRG_CONTROLLER_CONTROL_RIGHT_STICK_CLICK;
}

static gboolean
steam_is_gamepad_button_pressed (LrgInput         *input,
                                 gint              gamepad,
                                 GrlGamepadButton  button)
{
	if (!button_ok (button))
		return FALSE;

	return lrg_input_steam_controller_is_control_pressed (LRG_INPUT_STEAM_CONTROLLER (input), gamepad,
	                                                      (LrgControllerControl)button);
}

static gboolean
steam_is_gamepad_button_down (LrgInput         *input,
                              gint              gamepad,
                              GrlGamepadButton  button)
{
	if (!button_ok (button))
		return FALSE;

	return lrg_input_steam_controller_is_control_down (LRG_INPUT_STEAM_CONTROLLER (input), gamepad,
	                                                   (LrgControllerControl)button);
}

static gboolean
steam_is_gamepad_button_released (LrgInput         *input,
                                  gint              gamepad,
                                  GrlGamepadButton  button)
{
	if (!button_ok (button))
		return FALSE;

	return lrg_input_steam_controller_is_control_released (LRG_INPUT_STEAM_CONTROLLER (input), gamepad,
	                                                       (LrgControllerControl)button);
}

/* the stick dead zone, rescaled like LrgInputGamepad so there is no jump */
static gfloat
apply_dead_zone (gfloat value,
                 gfloat dead_zone)
{
	gfloat magnitude;
	gfloat range;

	magnitude = fabsf (value);
	if (magnitude < dead_zone)
		return 0.0f;

	range = 1.0f - dead_zone;
	if (range <= 0.0f)
		return 0.0f;

	return (value > 0.0f ? 1.0f : -1.0f) * ((magnitude - dead_zone) / range);
}

/*
 * steam_get_gamepad_axis:
 *
 * Sticks with the dead zone; the triggers as raylib reports them, -1.0
 * (released) to 1.0 (pulled).  On the 2015 pad the right "stick" is the
 * right trackpad, which the kernel reports on the same axes.
 */
static gfloat
steam_get_gamepad_axis (LrgInput       *input,
                        gint            gamepad,
                        GrlGamepadAxis  axis)
{
	LrgInputSteamController *self = LRG_INPUT_STEAM_CONTROLLER (input);
	Pad *pad;

	pad = connected_pad (self, gamepad);
	if (pad == NULL)
		return 0.0f;

	switch (axis)
	{
	case GRL_GAMEPAD_AXIS_LEFT_X:
		return apply_dead_zone (axis_unit (pad, AXIS_X), self->dead_zone);
	case GRL_GAMEPAD_AXIS_LEFT_Y:
		return apply_dead_zone (axis_unit (pad, AXIS_Y), self->dead_zone);
	case GRL_GAMEPAD_AXIS_RIGHT_X:
		return apply_dead_zone (axis_unit (pad, AXIS_RX), self->dead_zone);
	case GRL_GAMEPAD_AXIS_RIGHT_Y:
		return apply_dead_zone (axis_unit (pad, AXIS_RY), self->dead_zone);
	case GRL_GAMEPAD_AXIS_LEFT_TRIGGER:
		return trigger_unit (pad, AXIS_HAT2Y) * 2.0f - 1.0f;
	case GRL_GAMEPAD_AXIS_RIGHT_TRIGGER:
		return trigger_unit (pad, AXIS_HAT2X) * 2.0f - 1.0f;
	default:
		return 0.0f;
	}
}

static const gchar *
steam_get_gamepad_name (LrgInput *input,
                        gint      gamepad)
{
	Pad *pad;

	pad = connected_pad (LRG_INPUT_STEAM_CONTROLLER (input), gamepad);
	return pad != NULL ? pad->name : NULL;
}

static gboolean
steam_get_gamepad_ids (LrgInput *input,
                       gint      gamepad,
                       guint16  *vendor,
                       guint16  *product)
{
	Pad *pad;

	pad = connected_pad (LRG_INPUT_STEAM_CONTROLLER (input), gamepad);
	if (pad == NULL)
		return FALSE;

	if (vendor != NULL)
		*vendor = pad->vendor;
	if (product != NULL)
		*product = pad->product;

	return TRUE;
}

static void
lrg_input_steam_controller_class_init (LrgInputSteamControllerClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	LrgInputClass *input_class = LRG_INPUT_CLASS (klass);

	object_class->finalize = lrg_input_steam_controller_finalize;
	object_class->get_property = lrg_input_steam_controller_get_property;
	object_class->set_property = lrg_input_steam_controller_set_property;

	input_class->poll = steam_poll;
	input_class->is_gamepad_available = steam_is_gamepad_available;
	input_class->is_gamepad_button_pressed = steam_is_gamepad_button_pressed;
	input_class->is_gamepad_button_down = steam_is_gamepad_button_down;
	input_class->is_gamepad_button_released = steam_is_gamepad_button_released;
	input_class->get_gamepad_axis = steam_get_gamepad_axis;
	input_class->get_gamepad_name = steam_get_gamepad_name;
	input_class->get_gamepad_ids = steam_get_gamepad_ids;

	/**
	 * LrgInputSteamController:dead-zone:
	 *
	 * The stick dead zone (0.0 to 1.0) of lrg_input_get_gamepad_axis().
	 */
	properties[PROP_DEAD_ZONE] =
		g_param_spec_float ("dead-zone", "Dead zone", "Stick dead zone",
		                    0.0f, 1.0f, DEFAULT_DEAD_ZONE,
		                    G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgInputSteamController:rescan-interval:
	 *
	 * Seconds between automatic rescans for new pads; 0 turns them off.
	 */
	properties[PROP_RESCAN_INTERVAL] =
		g_param_spec_double ("rescan-interval", "Rescan interval", "Seconds between rescans",
		                     0.0, G_MAXDOUBLE, DEFAULT_RESCAN_INTERVAL,
		                     G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_input_steam_controller_init (LrgInputSteamController *self)
{
	gint i;

	self->dead_zone = DEFAULT_DEAD_ZONE;
	self->rescan_interval = DEFAULT_RESCAN_INTERVAL;
	self->failed_nodes = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

	for (i = 0; i < LRG_INPUT_STEAM_CONTROLLER_MAX_PADS; i++)
	{
		self->pads[i].pad_fd = -1;
		self->pads[i].sensors_fd = -1;
		self->pads[i].family = LRG_CONTROLLER_FAMILY_UNKNOWN;
	}
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgInput *
lrg_input_steam_controller_new_with_roots (const gchar *sysfs_root,
                                           const gchar *dev_root)
{
	LrgInputSteamController *self;

	self = g_object_new (LRG_TYPE_INPUT_STEAM_CONTROLLER, "name", "Steam Controller", NULL);
	self->sysfs_root = g_strdup (sysfs_root != NULL ? sysfs_root : "/sys");
	self->dev_root = g_strdup (dev_root != NULL ? dev_root : "/dev/input");

	return LRG_INPUT (self);
}

LrgInput *
lrg_input_steam_controller_new (void)
{
	return lrg_input_steam_controller_new_with_roots (NULL, NULL);
}

/*
 * lrg_input_steam_controller_rescan:
 *
 * Chunks: scan sysfs; free the slots of pads no longer there; open new
 * gamepads (with their sensors) in the first free slots; forget open
 * failures of nodes that went away, so a replugged pad is tried again.
 */
gint
lrg_input_steam_controller_rescan (LrgInputSteamController *self)
{
	g_autoptr(GPtrArray) found = NULL;
	GHashTableIter iter;
	gpointer key;
	gint count;
	guint i;
	gint slot;

	g_return_val_if_fail (LRG_IS_INPUT_STEAM_CONTROLLER (self), 0);

	self->last_scan_us = g_get_monotonic_time ();
	found = scan_devices (self->sysfs_root, self->dev_root);

	/* chunk 1: pads that are gone */
	for (slot = 0; slot < LRG_INPUT_STEAM_CONTROLLER_MAX_PADS; slot++)
	{
		Pad *pad = &self->pads[slot];
		gboolean present;

		if (!pad->connected)
			continue;

		present = FALSE;
		for (i = 0; i < found->len; i++)
		{
			Found *item = g_ptr_array_index (found, i);

			if (!item->sensors && g_strcmp0 (item->node, pad->pad_node) == 0)
			{
				present = TRUE;
				break;
			}
		}
		if (!present)
			pad_clear (pad);
	}

	/* chunk 2: new gamepads into free slots */
	for (i = 0; i < found->len; i++)
	{
		Found *item = g_ptr_array_index (found, i);
		gboolean open_already;
		Pad *free_pad;

		if (item->sensors || g_hash_table_contains (self->failed_nodes, item->node))
			continue;

		open_already = FALSE;
		free_pad = NULL;
		for (slot = 0; slot < LRG_INPUT_STEAM_CONTROLLER_MAX_PADS; slot++)
		{
			if (self->pads[slot].connected && g_strcmp0 (self->pads[slot].pad_node, item->node) == 0)
				open_already = TRUE;
			else if (!self->pads[slot].connected && free_pad == NULL)
				free_pad = &self->pads[slot];
		}
		if (open_already || free_pad == NULL)
			continue;

		if (!pad_open (free_pad, item, find_sensors_for (found, item)))
		{
			lrg_debug (LRG_LOG_DOMAIN_INPUT, "steam controller: cannot open %s: %s",
			           item->node, g_strerror (errno));
			g_hash_table_add (self->failed_nodes, g_strdup (item->node));
		}
	}

	/* chunk 3: forget failures of nodes that went away */
	g_hash_table_iter_init (&iter, self->failed_nodes);
	while (g_hash_table_iter_next (&iter, &key, NULL))
	{
		gboolean still_there;

		still_there = FALSE;
		for (i = 0; i < found->len; i++)
		{
			if (g_strcmp0 (((Found *)g_ptr_array_index (found, i))->node, key) == 0)
			{
				still_there = TRUE;
				break;
			}
		}
		if (!still_there)
			g_hash_table_iter_remove (&iter);
	}

	count = 0;
	for (slot = 0; slot < LRG_INPUT_STEAM_CONTROLLER_MAX_PADS; slot++)
	{
		if (self->pads[slot].connected)
			count++;
	}

	return count;
}

gint
lrg_input_steam_controller_get_pad_count (LrgInputSteamController *self)
{
	gint count;
	gint i;

	g_return_val_if_fail (LRG_IS_INPUT_STEAM_CONTROLLER (self), 0);

	count = 0;
	for (i = 0; i < LRG_INPUT_STEAM_CONTROLLER_MAX_PADS; i++)
	{
		if (self->pads[i].connected)
			count++;
	}

	return count;
}

LrgControllerFamily
lrg_input_steam_controller_get_family (LrgInputSteamController *self,
                                       gint                     pad)
{
	Pad *p;

	g_return_val_if_fail (LRG_IS_INPUT_STEAM_CONTROLLER (self), LRG_CONTROLLER_FAMILY_UNKNOWN);

	p = connected_pad (self, pad);
	return p != NULL ? p->family : LRG_CONTROLLER_FAMILY_UNKNOWN;
}

const gchar *
lrg_input_steam_controller_get_event_node (LrgInputSteamController *self,
                                           gint                     pad)
{
	Pad *p;

	g_return_val_if_fail (LRG_IS_INPUT_STEAM_CONTROLLER (self), NULL);

	p = connected_pad (self, pad);
	return p != NULL ? p->pad_node : NULL;
}

gboolean
lrg_input_steam_controller_has_motion (LrgInputSteamController *self,
                                       gint                     pad)
{
	Pad *p;

	g_return_val_if_fail (LRG_IS_INPUT_STEAM_CONTROLLER (self), FALSE);

	p = connected_pad (self, pad);
	return p != NULL && p->sensors_fd >= 0;
}

/* the state bit a public control reads, -1 for one that is not a button */
static gint
control_bit (LrgControllerControl control)
{
	switch (control)
	{
	case LRG_CONTROLLER_CONTROL_UNKNOWN:
	case LRG_CONTROLLER_CONTROL_TOUCHPAD:
	case LRG_CONTROLLER_CONTROL_LEFT_STICK:
	case LRG_CONTROLLER_CONTROL_RIGHT_STICK:
	case LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD:
	case LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD:
	case LRG_CONTROLLER_CONTROL_GYRO:
		return -1;
	default:
		if ((gint)control < 0 || (gint)control > (gint)LRG_CONTROLLER_CONTROL_GYRO)
			return -1;
		return (gint)control;
	}
}

gboolean
lrg_input_steam_controller_is_control_down (LrgInputSteamController *self,
                                            gint                     pad,
                                            LrgControllerControl     control)
{
	Pad *p;
	gint bit;

	g_return_val_if_fail (LRG_IS_INPUT_STEAM_CONTROLLER (self), FALSE);

	p = connected_pad (self, pad);
	bit = control_bit (control);
	if (p == NULL || bit < 0)
		return FALSE;

	return (p->down & BIT (bit)) != 0;
}

gboolean
lrg_input_steam_controller_is_control_pressed (LrgInputSteamController *self,
                                               gint                     pad,
                                               LrgControllerControl     control)
{
	Pad *p;
	gint bit;

	g_return_val_if_fail (LRG_IS_INPUT_STEAM_CONTROLLER (self), FALSE);

	p = connected_pad (self, pad);
	bit = control_bit (control);
	if (p == NULL || bit < 0)
		return FALSE;

	return (p->down & BIT (bit)) != 0 && (p->prev_down & BIT (bit)) == 0;
}

gboolean
lrg_input_steam_controller_is_control_released (LrgInputSteamController *self,
                                                gint                     pad,
                                                LrgControllerControl     control)
{
	Pad *p;
	gint bit;

	g_return_val_if_fail (LRG_IS_INPUT_STEAM_CONTROLLER (self), FALSE);

	p = connected_pad (self, pad);
	bit = control_bit (control);
	if (p == NULL || bit < 0)
		return FALSE;

	return (p->down & BIT (bit)) == 0 && (p->prev_down & BIT (bit)) != 0;
}

gfloat
lrg_input_steam_controller_get_trigger (LrgInputSteamController *self,
                                        gint                     pad,
                                        LrgControllerControl     trigger)
{
	Pad *p;

	g_return_val_if_fail (LRG_IS_INPUT_STEAM_CONTROLLER (self), 0.0f);

	p = connected_pad (self, pad);
	if (p == NULL)
		return 0.0f;

	if (trigger == LRG_CONTROLLER_CONTROL_LEFT_TRIGGER)
		return trigger_unit (p, AXIS_HAT2Y);
	if (trigger == LRG_CONTROLLER_CONTROL_RIGHT_TRIGGER)
		return trigger_unit (p, AXIS_HAT2X);

	return 0.0f;
}

/*
 * lrg_input_steam_controller_get_trackpad:
 *
 * The left pad is ABS_HAT0X/Y everywhere.  The right pad is ABS_HAT1X/Y on
 * the Deck and the 2026 pad, ABS_RX/RY on the 2015 pad (where it stands in
 * for the right stick).  Touch is the kernel's BTN_THUMB/BTN_THUMB2 on the
 * 2015 pad, a position off the dead centre elsewhere.
 */
gboolean
lrg_input_steam_controller_get_trackpad (LrgInputSteamController *self,
                                         gint                     pad,
                                         LrgControllerControl     trackpad,
                                         gfloat                  *x,
                                         gfloat                  *y,
                                         gboolean                *touched,
                                         gboolean                *clicked)
{
	Pad *p;
	guint code_x;
	guint code_y;
	gboolean is_touched;
	gboolean is_clicked;
	gfloat px;
	gfloat py;

	if (x != NULL)
		*x = 0.0f;
	if (y != NULL)
		*y = 0.0f;
	if (touched != NULL)
		*touched = FALSE;
	if (clicked != NULL)
		*clicked = FALSE;

	g_return_val_if_fail (LRG_IS_INPUT_STEAM_CONTROLLER (self), FALSE);

	p = connected_pad (self, pad);
	if (p == NULL)
		return FALSE;

	/* chunk 1: which axes and bits */
	if (trackpad == LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD)
	{
		code_x = AXIS_HAT0X;
		code_y = AXIS_HAT0Y;
		is_clicked = (p->down & BIT (LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD_CLICK)) != 0;
	}
	else if (trackpad == LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD)
	{
		code_x = p->kind == KIND_2015 ? AXIS_RX : AXIS_HAT1X;
		code_y = p->kind == KIND_2015 ? AXIS_RY : AXIS_HAT1Y;
		is_clicked = (p->down & BIT (LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD_CLICK)) != 0;
	}
	else
	{
		return FALSE;
	}

	/* chunk 2: the position, and whether a thumb is there */
	px = axis_unit (p, code_x);
	py = axis_unit (p, code_y);
	if (p->kind == KIND_2015)
	{
		is_touched = (p->down & BIT (trackpad == LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD ? BIT_LPAD_TOUCH
		                                                                                : BIT_RPAD_TOUCH)) != 0;
	}
	else
	{
		is_touched = p->abs[code_x] != 0 || p->abs[code_y] != 0;
	}

	if (!is_touched)
	{
		px = 0.0f;
		py = 0.0f;
	}

	if (x != NULL)
		*x = px;
	if (y != NULL)
		*y = py;
	if (touched != NULL)
		*touched = is_touched;
	if (clicked != NULL)
		*clicked = is_clicked;

	return TRUE;
}

/* a motion axis in its unit (per the axis's resolution) */
static gfloat
motion_unit (const Pad *pad,
             guint      code)
{
	gint32 res;

	res = pad->sensor_range[code].res;
	if (res <= 0)
		return 0.0f;

	return (gfloat)pad->sensor_abs[code] / (gfloat)res;
}

gboolean
lrg_input_steam_controller_get_motion (LrgInputSteamController *self,
                                       gint                     pad,
                                       LrgControllerMotion     *motion)
{
	Pad *p;

	g_return_val_if_fail (LRG_IS_INPUT_STEAM_CONTROLLER (self), FALSE);
	g_return_val_if_fail (motion != NULL, FALSE);

	memset (motion, 0, sizeof (LrgControllerMotion));

	p = connected_pad (self, pad);
	if (p == NULL || p->sensors_fd < 0)
		return FALSE;

	motion->gyro_x = motion_unit (p, AXIS_RX);
	motion->gyro_y = motion_unit (p, AXIS_RY);
	motion->gyro_z = motion_unit (p, AXIS_RZ);
	motion->accel_x = motion_unit (p, AXIS_X);
	motion->accel_y = motion_unit (p, AXIS_Y);
	motion->accel_z = motion_unit (p, AXIS_Z);
	motion->timestamp_us = p->timestamp_us;

	return TRUE;
}

gboolean
lrg_input_steam_controller_rumble (LrgInputSteamController  *self,
                                   gint                      pad,
                                   gdouble                   strong,
                                   gdouble                   weak,
                                   guint                     duration_ms,
                                   GError                  **error)
{
	Pad *p;

	g_return_val_if_fail (LRG_IS_INPUT_STEAM_CONTROLLER (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	p = connected_pad (self, pad);
	if (p == NULL)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "no Steam controller in slot %d", pad);
		return FALSE;
	}

	/* hid-steam gives the 2015 pad no force feedback; say so plainly */
	if (p->kind == KIND_2015)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
		                     "the 2015 Steam Controller has no force feedback in the Linux driver");
		return FALSE;
	}

	if (p->rumble == NULL)
		p->rumble = lrg_controller_rumble_new_for_node (p->pad_node);

	return lrg_controller_rumble_play (p->rumble, strong, weak, duration_ms, error);
}

void
lrg_input_steam_controller_set_dead_zone (LrgInputSteamController *self,
                                          gfloat                   dead_zone)
{
	g_return_if_fail (LRG_IS_INPUT_STEAM_CONTROLLER (self));

	dead_zone = CLAMP (dead_zone, 0.0f, 1.0f);
	if (self->dead_zone == dead_zone)
		return;

	self->dead_zone = dead_zone;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_DEAD_ZONE]);
}

gfloat
lrg_input_steam_controller_get_dead_zone (LrgInputSteamController *self)
{
	g_return_val_if_fail (LRG_IS_INPUT_STEAM_CONTROLLER (self), DEFAULT_DEAD_ZONE);

	return self->dead_zone;
}

void
lrg_input_steam_controller_set_rescan_interval (LrgInputSteamController *self,
                                                gdouble                  seconds)
{
	g_return_if_fail (LRG_IS_INPUT_STEAM_CONTROLLER (self));

	if (seconds < 0.0)
		seconds = 0.0;
	if (self->rescan_interval == seconds)
		return;

	self->rescan_interval = seconds;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_RESCAN_INTERVAL]);
}

gdouble
lrg_input_steam_controller_get_rescan_interval (LrgInputSteamController *self)
{
	g_return_val_if_fail (LRG_IS_INPUT_STEAM_CONTROLLER (self), DEFAULT_RESCAN_INTERVAL);

	return self->rescan_interval;
}
