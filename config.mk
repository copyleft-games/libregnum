# config.mk - Libregnum Build Configuration
#
# Copyright 2025 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# This file contains all configurable build options for Libregnum.
# Override any option on the command line: make DEBUG=1

# =============================================================================
# Project Root Path
# =============================================================================

# Determine the project root based on where config.mk is located
# This ensures paths work correctly when make is run from subdirectories
CONFIG_MK_PATH := $(dir $(lastword $(MAKEFILE_LIST)))
PROJECT_ROOT := $(realpath $(CONFIG_MK_PATH))

# Build target (native or cross) and the build directory suffix.  Cheap: only
# uname.  See build-aux/mk/target.mk and docs/cross-compile.org.
include $(PROJECT_ROOT)/build-aux/mk/target.mk

# =============================================================================
# Version Information
# =============================================================================

# Single source of truth for the release version: feeds lrg-version.h, the
# .pc file and the shared library name. Bump rules and tagging: AGENTS.md,
# "Versioning". API_VERSION and SO_VERSION below are separate.
VERSION_MAJOR := 0
VERSION_MINOR := 46
VERSION_MICRO := 0
VERSION := $(VERSION_MAJOR).$(VERSION_MINOR).$(VERSION_MICRO)

# API version for parallel installability (bump on ABI breaks)
API_VERSION := 1

# Shared library versioning (libtool-style: current:revision:age)
SO_VERSION := 0
SO_MINOR := 0
SO_RELEASE := 0

# =============================================================================
# Installation Directories
# =============================================================================

PREFIX ?= /usr/local
EXEC_PREFIX ?= $(PREFIX)
BINDIR ?= $(EXEC_PREFIX)/bin
LIBDIR ?= $(EXEC_PREFIX)/lib
INCLUDEDIR ?= $(PREFIX)/include
DATADIR ?= $(PREFIX)/share
DOCDIR ?= $(DATADIR)/doc/libregnum
GIRDIR ?= $(DATADIR)/gir-1.0
TYPELIBDIR ?= $(LIBDIR)/girepository-1.0
PKGCONFIGDIR ?= $(LIBDIR)/pkgconfig

# Where the library looks for the files `make install' puts under
# $(DATADIR)/libregnum (materials, editor themes).  Only the objects in
# LRG_DATADIR_OBJECTS (Makefile) get this flag, so another PREFIX rebuilds
# those and not the library.  DESTDIR is never part of it: it says where the
# files wait to be packed, not where they are when a program runs.  A relative
# PREFIX is made absolute, for a program runs in any folder.  Windows and
# Android get none: a path of the build machine means nothing there (on
# Windows it would be a folder of the current drive that anybody can make),
# and both find their files from the program or in its package.
ifneq (,$(filter windows android,$(LRG_TARGET_OS)))
    LRG_DATADIR_CFLAGS :=
else
    LRG_DATADIR_CFLAGS := -DLRG_DATADIR='"$(abspath $(DATADIR))"'
endif

# =============================================================================
# Build Options
# =============================================================================

# Build shared library (liblibregnum.so)
BUILD_SHARED ?= 1

# Build static library (liblibregnum.a)
BUILD_STATIC ?= 1

# Build GObject Introspection data (.gir and .typelib)
BUILD_GIR ?= 1

# Build unit tests
BUILD_TESTS ?= 1

# Build example programs
BUILD_EXAMPLES ?= 1

# Build documentation (requires gi-docgen)
BUILD_DOCS ?= 0

# Build the command-line tools and apps (lrgldr, lrgpack, lrgeditor,
# lrgeditorctl) as part of `make all'.  Targets without a desktop (Android)
# turn it off in their profile; the libraries are built either way.
BUILD_TOOLS ?= 1

# Build the editor/level authoring module (src/editor/). Off-able for headless
# or minimal builds; the rest of the engine builds without it.
BUILD_EDITOR ?= 1

# Build the standalone editor application (src/editor/ui/ and the lrgeditor
# binary, needs BUILD_EDITOR). Embedded hosts (e.g. cmacs) that provide their
# own panels can turn it off with BUILD_EDITOR_UI=0.
BUILD_EDITOR_UI ?= 1

# =============================================================================
# Dependency Paths
# =============================================================================

# Paths to submodule dependencies (use PROJECT_ROOT for consistency across subdirs)
GRAYLIB_DIR ?= $(PROJECT_ROOT)/deps/graylib
YAMLGLIB_DIR ?= $(PROJECT_ROOT)/deps/yaml-glib
CRISPY_DIR ?= $(PROJECT_ROOT)/deps/crispy

# =============================================================================
# Debug Configuration
# =============================================================================

# Debug build mode:
#   0 = Release build (-O2, no debug symbols)
#   1 = Debug build (-g3 -O0, full debug info for gdb)
DEBUG ?= 0

# Enable AddressSanitizer (requires DEBUG=1)
ASAN ?= 0

# Enable UndefinedBehaviorSanitizer (requires DEBUG=1)
UBSAN ?= 0

# Convenience flag: SANITIZE=1 implies DEBUG=1, ASAN=1, UBSAN=1 and builds
# into a separate build/sanitize/ directory so sanitized objects never collide
# with a normal debug build (avoids stale-object mis-links).
SANITIZE ?= 0

# Enable ThreadSanitizer: TSAN=1 implies DEBUG=1 and builds into build/tsan.
# GLib is not instrumented: see docs/building.org.
TSAN ?= 0

# Build-type subdirectory used by the vendored sub-deps that are built by their
# OWN recursive make (crispy via `make -C $(CRISPY_DIR) lib`, cad-glib via the
# cmacs canonical build).  Those Makefiles place their static archive in
# build/debug when DEBUG=1 (SANITIZE implies DEBUG=1) and build/release
# otherwise.  Because DEBUG=1 propagates to those sub-makes through MAKEFLAGS,
# their output dir MUST track our DEBUG/SANITIZE setting -- hardcoding
# build/release breaks the link the moment libregnum is built with DEBUG=1
# (e.g. cmacs's --enable-cmacs-deps-debug, now the default).
ifeq ($(SANITIZE),1)
    DEP_BUILD_TYPE := debug
else ifeq ($(TSAN),1)
    DEP_BUILD_TYPE := debug
else ifeq ($(DEBUG),1)
    DEP_BUILD_TYPE := debug
else
    DEP_BUILD_TYPE := release
endif

# Enable trace logging at compile time
ENABLE_TRACE ?= 0

# =============================================================================
# Compiler and Tools
# =============================================================================

CC ?= gcc
AR ?= ar
RANLIB ?= ranlib
PKG_CONFIG ?= pkg-config
INSTALL ?= install
INSTALL_DATA ?= $(INSTALL) -m 644
INSTALL_PROGRAM ?= $(INSTALL) -m 755
SED ?= sed
MKDIR_P ?= mkdir -p
RM ?= rm -f
RMDIR ?= rm -rf

# GObject Introspection tools
GIR_SCANNER ?= g-ir-scanner
GIR_COMPILER ?= g-ir-compiler
GLIB_MKENUMS ?= glib-mkenums

# Documentation tools
GI_DOCGEN ?= gi-docgen

# =============================================================================
# Compiler Flags
# =============================================================================

# C standard (gnu89, NO -pedantic)
CSTD := gnu89

# Warning flags (ZERO tolerance - warnings are errors)
WARN_CFLAGS := -Wall -Wextra -Werror
WARN_CFLAGS += -Wformat=2 -Wformat-security
WARN_CFLAGS += -Wnull-dereference
WARN_CFLAGS += -Wstack-protector
WARN_CFLAGS += -Wstrict-prototypes
WARN_CFLAGS += -Wmissing-prototypes
WARN_CFLAGS += -Wold-style-definition
WARN_CFLAGS += -Wdeclaration-after-statement
WARN_CFLAGS += -Wno-unused-parameter
LRG_PROJECT_WARN_CFLAGS := $(WARN_CFLAGS)

# Feature test macros
FEATURE_CFLAGS := -D_GNU_SOURCE

# Visibility for shared libraries
VISIBILITY_CFLAGS := -fvisibility=hidden

# Position independent code (required for shared libraries)
PIC_CFLAGS := -fPIC

# =============================================================================
# Game Module Flags
# =============================================================================

# Flags for building a libregnum game as a loadable module (.so). A game's
# main translation unit uses LRG_DEFINE_GAME_MODULE; building it with
# -DLRG_GAME_BUILD_MODULE emits the exported entry symbol instead of a main().
# The version script keeps everything but that entry symbol module-local.
GAME_MODULE_MAP := $(PROJECT_ROOT)/build-aux/lrg-game-module.map
GAME_MODULE_CFLAGS := $(PIC_CFLAGS) -DLRG_GAME_BUILD_MODULE=1
GAME_MODULE_LDFLAGS := -shared

# =============================================================================
# Platform Detection
# =============================================================================

UNAME_S := $(shell uname -s)
UNAME_M := $(shell uname -m)

ifeq ($(UNAME_S),Linux)
    PLATFORM := linux
    PLATFORM_LINUX := 1
else ifeq ($(UNAME_S),FreeBSD)
    PLATFORM := freebsd
    PLATFORM_FREEBSD := 1
else ifeq ($(UNAME_S),Darwin)
    PLATFORM := macos
    PLATFORM_MACOS := 1
else ifneq (,$(findstring MINGW,$(UNAME_S)))
    PLATFORM := windows
    PLATFORM_WINDOWS := 1
else ifneq (,$(findstring MSYS,$(UNAME_S)))
    PLATFORM := windows
    PLATFORM_WINDOWS := 1
else
    PLATFORM := unknown
endif

# =============================================================================
# Cross-Compilation Targets
# =============================================================================
#
# Usage: make LRG_TARGET=<target>   (windows-amd64, linux-arm64, android-arm64)
#        make WINDOWS=1 | ARM64=1 | ANDROID=1
#
# build-aux/mk/target.mk resolved the target above.  A cross target's profile
# (build-aux/mk/targets/<target>.mk) sets the toolchain (CC, AR, RANLIB,
# PKG_CONFIG), TARGET_PLATFORM and its forced feature defaults; it is read
# here, after the tool defaults, so its := assignments win over them while
# anything given on the command line still wins over the profile.
# Cross builds land in build/<type>-<target>/; see docs/cross-compile.org.

ifeq ($(LRG_IS_CROSS),1)
    # A cross build is dispatched by GNUmakefile (to the build container, or
    # on the host with NO_BUILD_CONTAINER=1).  Entered any other way -- from
    # tests/, examples/, bench/ or with -f Makefile -- it would build with
    # the host's tools into the target's directory; refuse instead.
    ifneq ($(LRG_VIA_GNUMAKEFILE)$(LRG_IN_CONTAINER)$(filter 1,$(NO_BUILD_CONTAINER)),)
    else ifneq ($(filter-out $(LRG_HOST_SAFE_GOALS),$(or $(MAKECMDGOALS),all)),)
        $(error A $(LRG_TARGET) build must start from the top-level directory: run 'make LRG_TARGET=$(LRG_TARGET) ...' (or its WINDOWS=1/ARM64=1/ANDROID=1 switch) in $(PROJECT_ROOT), or add NO_BUILD_CONTAINER=1 to build on the host)
    endif
    include $(LRG_TARGET_PROFILE)
    # Outside the build container (NO_BUILD_CONTAINER=1) the target's
    # toolchain must be installed.  Say so once instead of letting every
    # pkg-config probe below fail on its own.  A profile's
    # LRG_TOOLCHAIN_CHECK is a shell test of its real tools (and sysroot);
    # the default asks for CC and PKG_CONFIG on PATH.  Goals that never
    # compile (clean, print-target, ...) still work: they get a no-op
    # pkg-config.
    LRG_TOOLCHAIN_CHECK ?= command -v $(firstword $(CC)) && command -v $(firstword $(PKG_CONFIG))
    ifeq ($(shell { $(LRG_TOOLCHAIN_CHECK); } > /dev/null 2>&1 && echo ok),)
        ifneq ($(filter-out $(LRG_HOST_SAFE_GOALS),$(or $(MAKECMDGOALS),all)),)
            $(error The $(LRG_TARGET) toolchain is not installed ('$(LRG_TOOLCHAIN_CHECK)' failed). Build in the container (drop NO_BUILD_CONTAINER=1) or install the packages listed in docs/cross-compile.org, "Building without containers")
        endif
        PKG_CONFIG := :
    else ifeq ($(LRG_CC_IS_GCC),0)
        # A compiler other than gcc (Android's NDK clang) may not know
        # every flag in WARN_CFLAGS.  Keep each one it accepts as an
        # error-level check and drop only the unknown ones, so the build
        # stays warning-free with every check that compiler has.  One probe
        # per flag, cross only; `make print-target' lists what was dropped.
        WARN_CFLAGS := $(foreach flag,$(WARN_CFLAGS),$(if $(shell $(CC) -Werror $(flag) -E -x c /dev/null -o /dev/null > /dev/null 2>&1 && echo ok),$(flag)))
        LRG_DROPPED_WARN_CFLAGS := $(filter-out $(WARN_CFLAGS),$(LRG_PROJECT_WARN_CFLAGS))
        # and the profile's documented dialect gaps between gcc and that
        # compiler (LRG_DIALECT_WARN_CFLAGS: constructs gcc accepts silently
        # in gnu89 that are not bugs, e.g. Android's -Wno-typedef-redefinition)
        WARN_CFLAGS += $(LRG_DIALECT_WARN_CFLAGS)
    endif
else
    TARGET_PLATFORM := $(PLATFORM)
endif

# =============================================================================
# Steam SDK Integration (Opt-In)
# =============================================================================
#
# Usage: make STEAM=1
#
# Requires: Steamworks SDK in deps/steamworks_sdk
#           (git submodule: https://github.com/rlabrecque/SteamworksSDK)
#
# Uses the pure C flat API (steam_api_flat.h) - NO C++ required.

STEAM ?= 0

ifeq ($(STEAM),1)
    # Valve's own SDK zip has an sdk/ folder; the rlabrecque submodule has
    # public/ and redistributable_bin/ at its top
    STEAM_SDK_PATH := $(if $(wildcard $(PROJECT_ROOT)/deps/steamworks_sdk/sdk/public),$(PROJECT_ROOT)/deps/steamworks_sdk/sdk,$(PROJECT_ROOT)/deps/steamworks_sdk)
    STEAM_CFLAGS := -I$(STEAM_SDK_PATH)/public -DLRG_ENABLE_STEAM=1
    ifeq ($(TARGET_PLATFORM),windows)
        STEAM_LIBS := -L$(STEAM_SDK_PATH)/redistributable_bin/win64 -lsteam_api64
    else
        # the runpath lets programs linked against liblibregnum (the GIR
        # scanner, lrgldr, tests) find libsteam_api in a development tree;
        # a shipped game puts libsteam_api.so next to its binary instead
        STEAM_LIBS := -L$(STEAM_SDK_PATH)/redistributable_bin/linux64 -lsteam_api \
                      -Wl,-rpath,$(STEAM_SDK_PATH)/redistributable_bin/linux64
    endif
else
    STEAM_CFLAGS :=
    STEAM_LIBS :=
endif

# =============================================================================
# MCP Support (Opt-In) - For AI-assisted debugging
# =============================================================================
#
# Usage: make MCP=1
#
# Requires: mcp-glib in deps/mcp-glib
# Enables: MCP server for Claude Code / AI debugging integration
#
# Features:
#   - Input injection (keyboard, mouse, gamepad)
#   - Screenshot capture (base64 PNG)
#   - Engine state inspection
#   - ECS/World manipulation
#   - Save/Load triggering
#
# Note: HTTP transport requires libsoup-3.0 (already a dependency)

# =============================================================================
# CAD Integration (cad-glib: parametric CAD parts as scene nodes)
# =============================================================================
# Opt-in (CAD=1).  cad-glib is ALWAYS linked statically (its generated .pc
# Libs.private supplies the OpenCASCADE toolkits + libstdc++, so the OCCT
# probe lives in exactly one place).  It is located, in order:
#   1. CAD_GLIB_DIR set explicitly -- how a cmacs build points at ITS
#      canonical copy ($(abs_top_srcdir)/deps/cad-glib), which wins.
#   2. the bundled deps/cad-glib submodule -- so a standalone libregnum
#      checkout builds CAD parts independently (`make cad-glib` builds it).
#   3. a system install via pkg-config.

CAD ?= 0

CAD_GLIB_BUNDLED := $(PROJECT_ROOT)/deps/cad-glib

ifeq ($(CAD),1)
    # Standalone fallback: a cmacs build supplies CAD_GLIB_DIR and wins.
    ifeq ($(CAD_GLIB_DIR),)
        ifneq ($(wildcard $(CAD_GLIB_BUNDLED)/src/cad-glib.h),)
            CAD_GLIB_DIR := $(CAD_GLIB_BUNDLED)
        endif
    endif
    ifneq ($(CAD_GLIB_DIR),)
        CAD_CFLAGS := -I$(CAD_GLIB_DIR)/src -I$(CAD_GLIB_DIR)/build/$(DEP_BUILD_TYPE) -DLRG_ENABLE_CAD=1
        CAD_LIBS := $(CAD_GLIB_DIR)/build/$(DEP_BUILD_TYPE)/libcad-glib-1.0.a
        CAD_LIBS += $(shell sed -n 's/^Libs.private: //p' $(CAD_GLIB_DIR)/cad-glib-1.0.pc 2>/dev/null)
        CAD_LIBS += -lstdc++
    else
        CAD_CFLAGS := $(shell $(PKG_CONFIG) --cflags cad-glib-1.0) -DLRG_ENABLE_CAD=1
        CAD_LIBS := $(shell $(PKG_CONFIG) --libs cad-glib-1.0)
    endif
else
    CAD_CFLAGS :=
    CAD_LIBS :=
endif

# =============================================================================
# AI decisions (Opt-In): typed questions to decision models
# =============================================================================
# Opt-in (AI=1).  ai-glib (deps/ai-glib submodule, git@gitlab.com:
# zachpodbielniak/ai-glib.git) answers LrgDecider's typed questions
# through its AiDecider backends: TypeSafe's Jev, a local Ollama decision
# model, a Laya server (src/ai/lrg-decider.c).  Its static archive is
# linked into libregnum (only the objects the decision path uses), with
# the system libraries ai-glib builds against.  AI_GLIB_DIR points at
# another checkout.  Without it LrgDecider has only its scripted backend.

AI ?= 0

AI_GLIB_BUNDLED := $(PROJECT_ROOT)/deps/ai-glib
AI_PKG_DEPS := libsoup-3.0 json-glib-1.0 libxml-2.0 gio-unix-2.0 libdex-1 gstreamer-1.0 gstreamer-app-1.0

ifeq ($(AI),1)
    ifeq ($(AI_GLIB_DIR),)
        AI_GLIB_DIR := $(AI_GLIB_BUNDLED)
    endif
    AI_GLIB_STATIC := $(AI_GLIB_DIR)/build/$(DEP_BUILD_TYPE)/libai-glib-1.0.a
    AI_CFLAGS := -isystem $(AI_GLIB_DIR)/src -isystem $(AI_GLIB_DIR)/build/$(DEP_BUILD_TYPE) \
                 $(shell $(PKG_CONFIG) --cflags $(AI_PKG_DEPS)) -DLRG_ENABLE_AI=1
    # only the libraries the decision path's objects use stay needed
    AI_LIBS := $(AI_GLIB_STATIC) -Wl,--as-needed $(shell $(PKG_CONFIG) --libs $(AI_PKG_DEPS)) -lm -Wl,--no-as-needed
else
    AI_CFLAGS :=
    AI_LIBS :=
endif

MCP ?= 0

ifeq ($(MCP),1)
    MCP_GLIB_DIR := $(PROJECT_ROOT)/deps/mcp-glib
    MCP_CFLAGS := -I$(MCP_GLIB_DIR)/src -DLRG_ENABLE_MCP=1
    # Recursive (=), not :=: MCPGLIB_BUILDDIR is set further down (with the
    # other dependency build dirs), so an immediate expansion here gave
    # "-L -lmcp-glib-1.0", where -L swallowed the library flag as its
    # directory and mcp-glib was never linked.
    MCP_LIBS = -L$(MCPGLIB_BUILDDIR) -lmcp-glib-1.0
else
    MCP_CFLAGS :=
    MCP_LIBS :=
endif

# =============================================================================
# FFmpeg / libav (LrgVideoPlayer real-time decode backend)
# =============================================================================
# Opt-in (FFMPEG=1).  Enables the libavformat/libavcodec/libavutil/libswscale
# decode backend (src/video/lrg-video-decoder.c) driving LrgVideoPlayer's
# real-time decode-to-texture.  Without it the player keeps its test-pattern
# stub and the decoder translation unit compiles to nothing.  Requires the
# FFmpeg development packages (Fedora: ffmpeg-devel from RPM Fusion, or the
# libav*-free-devel set; Debian/Ubuntu: libavformat-dev libavcodec-dev
# libavutil-dev libswscale-dev libswresample-dev).  Since 0.10.0 it also
# gives LrgAudioEncoder its in-process encode/decode backend (libswresample).  HAS_FFMPEG is exported for the examples/tests
# sub-makes, which need FFMPEG_LIBS on their link line (the static archive does
# not carry its shared dependencies).

FFMPEG ?= 0

ifeq ($(FFMPEG),1)
    FFMPEG_PKGS := libavformat libavcodec libavutil libswscale libswresample
    FFMPEG_CFLAGS := $(shell $(PKG_CONFIG) --cflags $(FFMPEG_PKGS)) -DLRG_HAS_FFMPEG=1
    FFMPEG_LIBS := $(shell $(PKG_CONFIG) --libs $(FFMPEG_PKGS))
    HAS_FFMPEG := 1
else
    FFMPEG_CFLAGS :=
    FFMPEG_LIBS :=
    HAS_FFMPEG := 0
endif

# =============================================================================
# OpenXR (LrgOpenXRService -- real VR rendering + motion controllers)
# =============================================================================
# OPENXR=1 compiles the OpenXR backend of LrgVRService (src/vr/
# lrg-openxr-service.c) against the OpenXR loader; OPENXR=auto (the default)
# enables it when pkg-config finds `openxr'; OPENXR=0 leaves it a stub.  An
# embedder that runs several libregnum makes must give them all the same
# value, or each flip rebuilds the backend (see the stamp in the Makefile).  The backend binds to the current GL context
# through GLX or EGL, so the X11 and EGL headers are needed too (Fedora:
# openxr-devel libX11-devel mesa-libEGL-devel; Debian/Ubuntu: libopenxr-dev
# libx11-dev libegl-dev).  Without it the type still exists and initialize()
# reports LRG_VR_ERROR_NOT_AVAILABLE.  HAS_OPENXR is exported for the
# examples/tests sub-makes (the static archive does not carry -lopenxr_loader).

OPENXR ?= auto

ifeq ($(OPENXR),auto)
    OPENXR := $(shell $(PKG_CONFIG) --exists openxr 2>/dev/null && echo 1 || echo 0)
endif

ifeq ($(OPENXR),1)
    OPENXR_CFLAGS := $(shell $(PKG_CONFIG) --cflags openxr) -DLRG_HAS_OPENXR=1
    OPENXR_LIBS := $(shell $(PKG_CONFIG) --libs openxr)
    HAS_OPENXR := 1
else
    OPENXR_CFLAGS :=
    OPENXR_LIBS :=
    HAS_OPENXR := 0
endif

# ALSA sequencer MIDI output (LrgMidiOutputAlsa).  ALSA=auto (the default)
# enables it when pkg-config finds `alsa' (Fedora: alsa-lib-devel; Debian:
# libasound2-dev); ALSA=0 builds the type without its backend, and
# lrg_midi_output_alsa_new() then reports LRG_MIDI_OUTPUT_ERROR_UNSUPPORTED.
ALSA ?= auto

ifeq ($(ALSA),auto)
    ALSA := $(shell $(PKG_CONFIG) --exists alsa 2>/dev/null && echo 1 || echo 0)
endif

ifeq ($(ALSA),1)
    ALSA_CFLAGS := $(shell $(PKG_CONFIG) --cflags alsa) -DLRG_HAS_ALSA=1
    ALSA_LIBS := $(shell $(PKG_CONFIG) --libs alsa)
    HAS_ALSA := 1
else
    ALSA_CFLAGS :=
    ALSA_LIBS :=
    HAS_ALSA := 0
endif

# =============================================================================
# Library Names (Platform-Specific)
# =============================================================================

LIB_NAME := libregnum

ifeq ($(TARGET_PLATFORM),windows)
    # Windows: DLL naming convention (no lib prefix for DLL)
    LIB_STATIC := lib$(LIB_NAME).a
    LIB_SHARED := $(LIB_NAME).dll
    LIB_IMPORT := lib$(LIB_NAME).dll.a
    EXE_EXT := .exe
    # Platform-specific system libraries
    # ws2_32: Winsock (the MMO datagram transport's getpeername())
    PLATFORM_LIBS := -lopengl32 -lgdi32 -lwinmm -lshell32 -lws2_32
    # Windows shared library linker flags (use = for deferred expansion of LIBOUTDIR)
    LIB_LDFLAGS_PLATFORM = -shared -Wl,--out-implib,$(LIBOUTDIR)/$(LIB_IMPORT)
    # what src/core/lrg-numbers-windows.c stands before, so that every thread
    # comes to the same digits
    LRG_NUMBERS_WRAPPED := acos asin atan atanh cbrt cos cosh exp exp2 expm1 log log10 log1p log2 \
        sin sinh tan tanh erfc acosf asinf atanf cbrtf cosf coshf expf exp2f expm1f \
        logf log10f log1pf log2f sinf sinhf tanf tanhf atan2 hypot pow atan2f \
        hypotf powf sincos sincosf
    LIB_LDFLAGS_PLATFORM += $(addprefix -Wl$(comma)--wrap=,$(LRG_NUMBERS_WRAPPED))
else
    # Unix: standard .so naming with versioning
    LIB_STATIC := lib$(LIB_NAME).a
    LIB_SHARED := lib$(LIB_NAME).so
    LIB_SHARED_VERSION := $(LIB_SHARED).$(SO_VERSION).$(SO_MINOR).$(SO_RELEASE)
    LIB_SHARED_SONAME := $(LIB_SHARED).$(SO_VERSION)
    EXE_EXT :=
    # Platform-specific system libraries
    # A target profile may replace the desktop set (Android: EGL, GLES 3,
    # libandroid, liblog)
    PLATFORM_LIBS := $(or $(LRG_PLATFORM_LIBS),-lGL -lm -lpthread -ldl -lrt -lX11)
    # graylib's embedded raylib also gets GLFW's Wayland backend when the
    # Wayland development files exist (WAYLAND=auto|1|0, forwarded to
    # graylib); its libraries then belong on our link line too
    WAYLAND ?= auto
    LRG_WAYLAND_PKGS := wayland-client wayland-cursor wayland-egl xkbcommon
    ifeq ($(WAYLAND),auto)
        LRG_WAYLAND := $(shell $(PKG_CONFIG) --exists $(LRG_WAYLAND_PKGS) && \
                              command -v wayland-scanner >/dev/null 2>&1 && echo 1 || echo 0)
    else
        LRG_WAYLAND := $(WAYLAND)
    endif
    ifeq ($(LRG_WAYLAND),1)
        PLATFORM_LIBS += $(shell $(PKG_CONFIG) --libs $(LRG_WAYLAND_PKGS))
        # Input methods and the clipboard's pictures (src/ui/lrg-wayland.c)
        # speak a protocol whose description wayland-protocols installs
        LRG_WL_PROTOCOLS := $(shell $(PKG_CONFIG) --variable=pkgdatadir wayland-protocols 2>/dev/null)
        LRG_TEXT_INPUT_XML := $(wildcard $(LRG_WL_PROTOCOLS)/unstable/text-input/text-input-unstable-v3.xml)
        HAS_WAYLAND_INPUT := $(if $(LRG_TEXT_INPUT_XML),1,0)
    endif
    # Unix shared library linker flags
    LIB_LDFLAGS_PLATFORM = -shared -Wl,-soname,$(LIB_SHARED_SONAME)
    # and may add link flags (Android: 16 KB page alignment)
    ifneq ($(strip $(LRG_PLATFORM_LDFLAGS)),)
        LIB_LDFLAGS_PLATFORM += $(LRG_PLATFORM_LDFLAGS)
    endif
endif

# GIR output names
GIR_NAME := Libregnum-$(API_VERSION).gir
TYPELIB_NAME := Libregnum-$(API_VERSION).typelib

# pkg-config file
PC_FILE := libregnum-$(API_VERSION).pc

# =============================================================================
# Build Directories
# =============================================================================

# A cross target appends its suffix (build/release-windows-amd64, ...); the
# native build keeps build/release and build/debug.  SANITIZE is native-only
# (target.mk rejects it for a cross target).
ifeq ($(SANITIZE),1)
    # Sanitized build: implies debug + both sanitizers, isolated output dir.
    DEBUG := 1
    ASAN := 1
    UBSAN := 1
    BUILDDIR := build/sanitize
else ifeq ($(TSAN),1)
    DEBUG := 1
    BUILDDIR := build/tsan
else ifeq ($(MINIMAL_FEATURES),1)
    # Every optional dependency left out (SOUP=0 LIBPQ=0, below), in its own
    # directory: `make test-minimal-features' checks the stubs natively.
    BUILDDIR := build/minimal
else ifeq ($(DEBUG),1)
    BUILDDIR := build/debug$(LRG_BUILD_SUFFIX)
else
    BUILDDIR := build/release$(LRG_BUILD_SUFFIX)
endif

OBJDIR := $(BUILDDIR)/obj
LIBOUTDIR := $(BUILDDIR)/lib
GIROUTDIR := $(BUILDDIR)/gir

# =============================================================================
# Dependency pkg-config
# =============================================================================

# Core GLib dependencies (required)
# gio-unix-2.0: the DAP, editor and control servers/clients include
# <gio/gunixinputstream.h> and friends, which live in
# /usr/include/gio-unix-2.0 and are reachable only through this module.
# Where it built without it, the path arrived by accident through an
# optional dependency's cflags (gio-unix-2.0 in AI_PKG_DEPS); Ubuntu
# 24.04, without those, failed in lrg-dap-server.c.
# Windows has no gio-unix-2.0, and one missing module makes the whole
# pkg-config query print nothing, so it is asked for only where it exists
LRG_GIO_UNIX_PKG := $(if $(filter windows,$(TARGET_PLATFORM)),,gio-unix-2.0)
GLIB_CFLAGS := $(shell $(PKG_CONFIG) --cflags glib-2.0 gobject-2.0 gio-2.0 $(LRG_GIO_UNIX_PKG) gmodule-2.0)
GLIB_LIBS := $(shell $(PKG_CONFIG) --libs glib-2.0 gobject-2.0 gio-2.0 $(LRG_GIO_UNIX_PKG) gmodule-2.0)

# json-glib (for yaml-glib interop, required)
JSON_CFLAGS := $(shell $(PKG_CONFIG) --cflags json-glib-1.0)
JSON_LIBS := $(shell $(PKG_CONFIG) --libs json-glib-1.0)

# libsoup3 (for the HTTP analytics backend).  Required unless SOUP=0, which
# builds LrgAnalyticsBackendHttp without it: every send then fails with
# LRG_ANALYTICS_ERROR_BACKEND and batches stay queued (LRG_WITHOUT_SOUP).
# The Android profile sets SOUP=0 (no libsoup in its GLib stack).
ifeq ($(MINIMAL_FEATURES),1)
    SOUP := 0
    LIBPQ := 0
endif
SOUP ?= 1
ifeq ($(SOUP),1)
    SOUP_CFLAGS := $(shell $(PKG_CONFIG) --cflags libsoup-3.0)
    SOUP_LIBS := $(shell $(PKG_CONFIG) --libs libsoup-3.0)
else
    SOUP_CFLAGS :=
    SOUP_LIBS :=
endif

# libpq (the MMO store's PostgreSQL backend).  Required unless LIBPQ=0,
# which makes lrg_mmo_store_new_postgres() fail with
# G_IO_ERROR_NOT_SUPPORTED (LRG_WITHOUT_LIBPQ); the SQLite and in-memory
# stores are unaffected.  The Android profile sets LIBPQ=0.
LIBPQ ?= 1
LIBPQ_PKG := $(if $(filter 1,$(LIBPQ)),libpq)

# libyaml (for yaml-glib, required)
YAML_CFLAGS := $(shell $(PKG_CONFIG) --cflags yaml-0.1)
YAML_LIBS := $(shell $(PKG_CONFIG) --libs yaml-0.1)

# libdex for async (not available for Windows cross-compile)
ifeq ($(TARGET_PLATFORM),windows)
    DEX_CFLAGS :=
    DEX_LIBS :=
    HAS_LIBDEX := 0
else
    DEX_CFLAGS := $(shell $(PKG_CONFIG) --cflags libdex-1 2>/dev/null)
    DEX_LIBS := $(shell $(PKG_CONFIG) --libs libdex-1 2>/dev/null)
    ifneq ($(DEX_CFLAGS),)
        HAS_LIBDEX := 1
    else
        HAS_LIBDEX := 0
    endif
endif

# LuaJIT for scripting (optional)
ifeq ($(TARGET_PLATFORM),windows)
    LUAJIT_CFLAGS :=
    LUAJIT_LIBS :=
    HAS_LUAJIT := 0
else
    LUAJIT_CFLAGS := $(shell $(PKG_CONFIG) --cflags luajit 2>/dev/null)
    LUAJIT_LIBS := $(shell $(PKG_CONFIG) --libs luajit 2>/dev/null)
    ifneq ($(LUAJIT_CFLAGS),)
        HAS_LUAJIT := 1
    else
        HAS_LUAJIT := 0
    endif
endif

# fribidi for right-to-left text in the UI (optional; Fedora: fribidi-devel)
FRIBIDI ?= 1
ifeq ($(FRIBIDI),1)
    FRIBIDI_CFLAGS := $(shell $(PKG_CONFIG) --cflags fribidi 2>/dev/null)
    FRIBIDI_LIBS := $(shell $(PKG_CONFIG) --libs fribidi 2>/dev/null)
    ifneq ($(FRIBIDI_LIBS),)
        HAS_FRIBIDI := 1
    else
        HAS_FRIBIDI := 0
    endif
else
    FRIBIDI_CFLAGS :=
    FRIBIDI_LIBS :=
    HAS_FRIBIDI := 0
endif

# HarfBuzz for scripts whose letters join, stack or carry marks (optional; Fedora: harfbuzz-devel)
HARFBUZZ ?= 1
ifeq ($(HARFBUZZ),1)
    HARFBUZZ_CFLAGS := $(shell $(PKG_CONFIG) --cflags 'harfbuzz >= 7.0' 2>/dev/null)
    HARFBUZZ_LIBS := $(shell $(PKG_CONFIG) --libs 'harfbuzz >= 7.0' 2>/dev/null)
    ifneq ($(HARFBUZZ_LIBS),)
        HAS_HARFBUZZ := 1
    else
        HAS_HARFBUZZ := 0
    endif
else
    HARFBUZZ_CFLAGS :=
    HARFBUZZ_LIBS :=
    HAS_HARFBUZZ := 0
endif

# Python 3 for scripting (optional, not for cross-compile)
ifeq ($(TARGET_PLATFORM),windows)
    PYTHON_CFLAGS :=
    PYTHON_LIBS :=
    HAS_PYTHON := 0
else
    PYTHON_CFLAGS := $(shell $(PKG_CONFIG) --cflags python3-embed 2>/dev/null)
    PYTHON_LIBS := $(shell $(PKG_CONFIG) --libs python3-embed 2>/dev/null)
    ifneq ($(PYTHON_CFLAGS),)
        HAS_PYTHON := 1
    else
        HAS_PYTHON := 0
    endif
endif

# GObject Introspection runtime (only for native builds with GIR)
ifeq ($(BUILD_GIR),1)
    # Use GLib's integrated GIRepository 3.0 (girepository-2.0), not the legacy
    # libgirepository-1.0 (gobject-introspection-1.0).  On GLib >= 2.80 the two
    # both register a "GIRepository" GType, so linking the legacy one alongside
    # gjs / modern pygobject aborts with a duplicate-registration fatal.
    GI_RUNTIME_CFLAGS := $(shell $(PKG_CONFIG) --cflags girepository-2.0 2>/dev/null)
    GI_RUNTIME_LIBS := $(shell $(PKG_CONFIG) --libs girepository-2.0 2>/dev/null)
    ifneq ($(GI_RUNTIME_CFLAGS),)
        HAS_GI := 1
    else
        HAS_GI := 0
    endif
else
    GI_RUNTIME_CFLAGS :=
    GI_RUNTIME_LIBS :=
    HAS_GI := 0
endif

# Python's pygobject bridge (lrg-scripting-pygobject.c) includes the GI
# scripting base (girepository.h), so the Python backend requires the GI
# runtime.  This gate runs after HAS_GI is known (the Python block above runs
# before it).  Without GI (e.g. BUILD_GIR=0 and no GI_RUNTIME override) disable
# Python so the build doesn't fail on girepository.h.  (Gjs is gated the same
# way in its own block below.)  cmacs passes HAS_GI=1 + GI_RUNTIME_*, so both
# stay enabled there.
ifneq ($(HAS_GI),1)
    ifeq ($(HAS_PYTHON),1)
        PYTHON_CFLAGS :=
        PYTHON_LIBS :=
        HAS_PYTHON := 0
    endif
endif

# Gjs (GNOME JavaScript) for scripting (optional, not for cross-compile)
ifeq ($(TARGET_PLATFORM),windows)
    GJS_CFLAGS :=
    GJS_LIBS :=
    HAS_GJS := 0
else
    GJS_CFLAGS := $(shell $(PKG_CONFIG) --cflags gjs-1.0 2>/dev/null)
    GJS_LIBS := $(shell $(PKG_CONFIG) --libs gjs-1.0 2>/dev/null)
    # The gjs backend (LrgScriptingGjs) extends LrgScriptingGI, which needs the
    # GObject-Introspection runtime (girepository.h).  Require HAS_GI: without it
    # (e.g. BUILD_GIR=0 without GI_RUNTIME flags) gjs cannot compile, so disable
    # it rather than break the build when gjs-1.0 is installed but GI is not set.
    ifneq ($(GJS_CFLAGS),)
        ifeq ($(HAS_GI),1)
            HAS_GJS := 1
        else
            GJS_CFLAGS :=
            GJS_LIBS :=
            HAS_GJS := 0
        endif
    else
        HAS_GJS := 0
    endif
endif

# Crispy (compiled-C) scripting backend.  Vendored as the deps/crispy git
# submodule and built by libregnum itself -- no system crispy / pkg-config
# needed, so libregnum builds standalone with its own dependency.  On by
# default (native only); CRISPY=0 disables it.  Gated on the submodule being
# present so a checkout without it still builds (just without crispy).  Crispy's
# own deps (glib/gobject/gio/gmodule) are already in GLIB_LIBS, and its static
# archive is whole-archived via ALL_LIBS + bundled into liblibregnum.a, so
# CRISPY_LIBS stays empty.
CRISPY ?= 1
ifeq ($(TARGET_PLATFORM),windows)
    CRISPY_CFLAGS :=
    CRISPY_LIBS :=
    HAS_CRISPY := 0
else ifeq ($(CRISPY),1)
    ifneq ($(wildcard $(CRISPY_DIR)/src/crispy.h),)
        CRISPY_CFLAGS := -I$(CRISPY_DIR)/src
        CRISPY_LIBS :=
        HAS_CRISPY := 1
    else
        CRISPY_CFLAGS :=
        CRISPY_LIBS :=
        HAS_CRISPY := 0
    endif
else
    CRISPY_CFLAGS :=
    CRISPY_LIBS :=
    HAS_CRISPY := 0
endif

# Combined dependency flags (use -isystem to suppress warnings from deps)
OPENSSL_CFLAGS := $(shell $(PKG_CONFIG) --cflags openssl)
OPENSSL_LIBS := $(shell $(PKG_CONFIG) --libs openssl)

SQLITE_CFLAGS := $(shell $(PKG_CONFIG) --cflags sqlite3)
SQLITE_LIBS := $(shell $(PKG_CONFIG) --libs sqlite3)

DEP_CFLAGS := $(shell $(PKG_CONFIG) --cflags zlib $(LIBPQ_PKG)) $(OPENSSL_CFLAGS) $(SQLITE_CFLAGS) $(GLIB_CFLAGS) $(DEX_CFLAGS) $(JSON_CFLAGS) $(YAML_CFLAGS) $(SOUP_CFLAGS) $(FRIBIDI_CFLAGS) $(HARFBUZZ_CFLAGS) $(LUAJIT_CFLAGS) $(PYTHON_CFLAGS) $(GI_RUNTIME_CFLAGS) $(GJS_CFLAGS) $(CRISPY_CFLAGS)
DEP_LIBS := $(shell $(PKG_CONFIG) --libs zlib $(LIBPQ_PKG)) $(OPENSSL_LIBS) $(SQLITE_LIBS) $(GLIB_LIBS) $(DEX_LIBS) $(JSON_LIBS) $(YAML_LIBS) $(SOUP_LIBS) $(FRIBIDI_LIBS) $(HARFBUZZ_LIBS) $(LUAJIT_LIBS) $(PYTHON_LIBS) $(GI_RUNTIME_LIBS) $(GJS_LIBS) $(CRISPY_LIBS)

# Graylib and yaml-glib (built from submodules)
# Also include raylib headers for rlgl.h etc.
GRAYLIB_CFLAGS := -I$(GRAYLIB_DIR)/src -I$(GRAYLIB_DIR)/deps/raylib/src
YAMLGLIB_CFLAGS := -I$(YAMLGLIB_DIR)/src

# Where the bundled dependencies build.  Natively: inside each submodule, as
# always (cmacs links against these paths).  A cross target builds its own
# copies under its build directory, $(BUILDDIR)/deps/<name>, so targets
# never overwrite each other's archives; the Makefile hands these
# directories to the sub-makes (BUILDDIR=..., graylib's RAYLIB_BUILD_DIR=...).
ifeq ($(LRG_IS_CROSS),1)
    DEP_OUT           := $(PROJECT_ROOT)/$(BUILDDIR)/deps
    GRAYLIB_BUILDDIR  := $(DEP_OUT)/graylib
    RAYLIB_BUILD_DIR  := $(DEP_OUT)/raylib
    YAMLGLIB_BUILDDIR := $(DEP_OUT)/yaml-glib
    CRISPY_BUILDDIR   := $(DEP_OUT)/crispy
    MCPGLIB_BUILDDIR  := $(DEP_OUT)/mcp-glib
else
    DEP_OUT           :=
    GRAYLIB_BUILDDIR  := $(GRAYLIB_DIR)/build
    RAYLIB_BUILD_DIR  := $(GRAYLIB_DIR)/deps/raylib/src
    YAMLGLIB_BUILDDIR := $(YAMLGLIB_DIR)/build
    CRISPY_BUILDDIR   := $(CRISPY_DIR)/build
    MCPGLIB_BUILDDIR  := $(PROJECT_ROOT)/deps/mcp-glib/build
endif

# Static archives for embedding graylib, raylib, and yaml-glib into libregnum
GRAYLIB_STATIC  := $(GRAYLIB_BUILDDIR)/lib/libgraylib.a
RAYLIB_STATIC   := $(RAYLIB_BUILD_DIR)/libraylib.a
# yaml-glib (its three-file Makefile) builds into build/<debug|release>/,
# keyed on DEBUG like crispy: DEP_BUILD_FLAGS forwards DEBUG to it
YAMLGLIB_STATIC := $(YAMLGLIB_BUILDDIR)/$(DEP_BUILD_TYPE)/libyaml-glib-1.0.a
CRISPY_STATIC   := $(CRISPY_BUILDDIR)/$(DEP_BUILD_TYPE)/libcrispy.a

# =============================================================================
# Composite Flags
# =============================================================================

# Base CFLAGS
#
# -include stdbool.h: under gnu89 <raylib.h> declares `bool` as an int-sized
# enum, but raylib (C99) returns and stores a one-byte _Bool. Callers then
# read garbage from the upper bytes (IsMouseButtonDown() "held" forever,
# RayCollision.hit and Music.looping read through padding). GCC accepts
# _Bool in gnu89, so defining `bool` first makes the prototypes and struct
# layouts match raylib's ABI.
BASE_CFLAGS := -std=$(CSTD) -include stdbool.h $(WARN_CFLAGS) $(FEATURE_CFLAGS)

# Debug/Release flags
ifeq ($(DEBUG),1)
    OPT_CFLAGS := -g3 -O0 -DLRG_DEBUG=1
else
    OPT_CFLAGS := -O2 -DNDEBUG
    # Bind calls between our own functions locally even though the
    # library is -fPIC, and compile GObject cast macros (LRG_WIDGET (x)...)
    # to plain casts; g_return_if_fail() argument checks stay on.
    OPT_CFLAGS += -fno-semantic-interposition -DG_DISABLE_CAST_CHECKS
endif

# Determinism contract (docs/modules/replay/determinism.org): never fuse
# a*b+c into an FMA. GCC contracts by default in GNU modes wherever the
# target has FMA (every aarch64, x86-64 with -mfma), which rounds once
# instead of twice and gives different float results than other machines
# and other optimization levels; replays, golden checksums and rollback
# peers must agree bit for bit. No change on baseline x86-64 (no FMA).
OPT_CFLAGS += -ffp-contract=off

# Trace flag
ifeq ($(ENABLE_TRACE),1)
    OPT_CFLAGS += -DLRG_ENABLE_TRACE=1
endif

# Optional dependency availability flags
ifeq ($(HAS_LIBDEX),1)
    OPT_CFLAGS += -DLRG_HAS_LIBDEX=1
endif
ifeq ($(HAS_LUAJIT),1)
    OPT_CFLAGS += -DLRG_HAS_LUAJIT=1
endif
ifeq ($(HAS_HARFBUZZ),1)
    OPT_CFLAGS += -DLRG_HAS_HARFBUZZ=1
endif
ifeq ($(HAS_FRIBIDI),1)
    OPT_CFLAGS += -DLRG_HAS_FRIBIDI=1
endif
ifeq ($(HAS_WAYLAND_INPUT),1)
    OPT_CFLAGS += -DLRG_HAS_WAYLAND_INPUT=1 -I$(CURDIR)/$(BUILDDIR)/protocol
endif
ifeq ($(HAS_PYTHON),1)
    OPT_CFLAGS += -DLRG_HAS_PYTHON=1
endif
ifeq ($(HAS_GJS),1)
    OPT_CFLAGS += -DLRG_HAS_GJS=1
endif
ifeq ($(HAS_GI),1)
    OPT_CFLAGS += -DLRG_HAS_GI=1
endif
ifeq ($(BUILD_EDITOR),1)
    OPT_CFLAGS += -DLRG_BUILD_EDITOR=1
endif
ifeq ($(HAS_CRISPY),1)
    OPT_CFLAGS += -DLRG_HAS_CRISPY=1
endif
# Optional dependencies that are on by default are marked when OFF, so the
# default build's command lines stay as they were
ifneq ($(SOUP),1)
    OPT_CFLAGS += -DLRG_WITHOUT_SOUP=1
endif
ifneq ($(LIBPQ),1)
    OPT_CFLAGS += -DLRG_WITHOUT_LIBPQ=1
endif
ifeq ($(BUILD_EDITOR_UI),1)
    OPT_CFLAGS += -DLRG_BUILD_EDITOR_UI=1
endif

# Platform marker for the source (Android is not LRG_PLATFORM_LINUX: bionic
# differs from glibc where the code checks, e.g. no execinfo before API 33)
ifeq ($(TARGET_PLATFORM),windows)
    OPT_CFLAGS += -DLRG_PLATFORM_WINDOWS=1
else ifeq ($(TARGET_PLATFORM),android)
    OPT_CFLAGS += -DLRG_PLATFORM_ANDROID=1
else
    OPT_CFLAGS += -DLRG_PLATFORM_LINUX=1
endif

# Sanitizer flags
ifeq ($(ASAN),1)
ifeq ($(DEBUG),1)
    OPT_CFLAGS += -fsanitize=address -fno-omit-frame-pointer
    SANITIZER_LIBS := -fsanitize=address
endif
endif

ifeq ($(UBSAN),1)
ifeq ($(DEBUG),1)
    OPT_CFLAGS += -fsanitize=undefined
    SANITIZER_LIBS += -fsanitize=undefined
endif
endif

comma ?= ,
ifeq ($(TSAN),1)
    OPT_CFLAGS += -fsanitize=thread -fno-omit-frame-pointer -O1 -Wno-maybe-uninitialized -Wno-null-dereference -Wno-stringop-overflow '-Dtarget_clones(...)='
    # TSAN_LIBDIR: where libtsan.so is, when the system has none
    SANITIZER_LIBS := $(if $(TSAN_LIBDIR),-L$(TSAN_LIBDIR) -Wl$(comma)-rpath$(comma)$(TSAN_LIBDIR)) -fsanitize=thread
endif

# Library compilation flags
LIB_CFLAGS := $(BASE_CFLAGS) $(OPT_CFLAGS) $(PIC_CFLAGS) $(VISIBILITY_CFLAGS)
LIB_CFLAGS += -DLIBREGNUM_COMPILATION
LIB_CFLAGS += -isystem $(GRAYLIB_DIR)/src
LIB_CFLAGS += -isystem $(GRAYLIB_DIR)/deps/raylib/src
LIB_CFLAGS += -isystem $(YAMLGLIB_DIR)/src
LIB_CFLAGS += $(subst -I,-isystem ,$(DEP_CFLAGS))
LIB_CFLAGS += -I$(CURDIR)/src
LIB_CFLAGS += $(STEAM_CFLAGS)
LIB_CFLAGS += $(MCP_CFLAGS)
LIB_CFLAGS += $(CAD_CFLAGS)
LIB_CFLAGS += $(AI_CFLAGS)
LIB_CFLAGS += $(FFMPEG_CFLAGS)
LIB_CFLAGS += $(OPENXR_CFLAGS)
LIB_CFLAGS += $(ALSA_CFLAGS)
# a target profile's extra compile flags (Android: the NDK's
# native_app_glue headers for src/core/lrg-platform.c)
ifneq ($(strip $(LRG_TARGET_CFLAGS)),)
    LIB_CFLAGS += $(LRG_TARGET_CFLAGS)
endif

# Library link flags (use platform-specific flags)
LIB_LDFLAGS := $(LIB_LDFLAGS_PLATFORM)

# All libraries to link (include platform-specific libs).
# NOTE: the embedded dep archives must come FIRST and the system/pkg-config
# libs AFTER them.  Debian/Ubuntu gcc passes -Wl,--as-needed by default, and
# a shared library listed before the archive that needs its symbols gets
# dropped from DT_NEEDED -- liblibregnum.so is then left with undefined
# X11/yaml references and every executable linked against it (e.g. the GIR
# scanner dumper) fails.  Fedora's ld records them regardless, which masked
# the misordering.
ALL_LIBS := $(SANITIZER_LIBS)
ifeq ($(TARGET_PLATFORM),windows)
    # Windows: link against import libraries for DLLs
    # Note: libregnum.dll requires graylib.dll and yaml-glib.dll at runtime
    ALL_LIBS += -L$(GRAYLIB_BUILDDIR)/lib -lgraylib
    ALL_LIBS += -L$(YAMLGLIB_BUILDDIR)/$(DEP_BUILD_TYPE) -lyaml-glib-1.0
else
    # Unix: embed graylib, raylib, and yaml-glib directly into libregnum (self-contained).
    # --whole-archive ensures all graylib/yaml-glib symbols are included.
    # raylib is linked normally (not --whole-archive) to avoid pulling in its entire
    # rcore.o, but --allow-multiple-definition is needed because raylib's inline math
    # functions (Vector2*, Matrix*, etc.) get compiled into both libregnum's .o files
    # (via raymath.h includes) and into rcore.o -- all definitions are identical.
    ALL_LIBS += -Wl,--whole-archive $(GRAYLIB_STATIC) $(YAMLGLIB_STATIC) -Wl,--no-whole-archive
    # Vendored crispy: whole-archive its static lib so LrgScriptingCrispy resolves
    # (its glib/gio/gmodule deps come from GLIB_LIBS).
    ifeq ($(HAS_CRISPY),1)
        ALL_LIBS += -Wl,--whole-archive $(CRISPY_STATIC) -Wl,--no-whole-archive
        # crispy-repl.c pulls in readline; resolve those symbols here since the
        # whole-archived crispy objects bring them into liblibregnum.  Without
        # this the GIR scanner's executable link fails on undefined readline
        # symbols (a shared-lib link tolerates them, an executable does not).
        ALL_LIBS += $(shell $(PKG_CONFIG) --libs readline 2>/dev/null || echo -lreadline)
    endif
    ALL_LIBS += -Wl,--allow-multiple-definition $(RAYLIB_STATIC)
endif
ALL_LIBS += $(DEP_LIBS) $(PLATFORM_LIBS)
ALL_LIBS += $(STEAM_LIBS)
ALL_LIBS += $(MCP_LIBS)
ALL_LIBS += $(CAD_LIBS)
ALL_LIBS += $(AI_LIBS)
ALL_LIBS += $(FFMPEG_LIBS)
ALL_LIBS += $(OPENXR_LIBS)
ALL_LIBS += $(ALSA_LIBS)

# =============================================================================
# GIR Scanner Flags
# =============================================================================

GIR_SCANNER_FLAGS := \
    --warn-all \
    --warn-error \
    --namespace=Libregnum \
    --nsversion=$(API_VERSION) \
    --identifier-prefix=Lrg \
    --symbol-prefix=lrg \
    --c-include="libregnum.h" \
    --pkg=glib-2.0 \
    --pkg=gobject-2.0 \
    --pkg=gio-2.0 \
    --pkg=libdex-1 \
    --pkg=json-glib-1.0 \
    --pkg=girepository-2.0 \
    --include=GLib-2.0 \
    --include=GObject-2.0 \
    --include=Gio-2.0 \
    --include=Dex-1 \
    --include=Json-1.0 \
    --include=Graylib-1 \
    -DLIBREGNUM_COMPILATION \
    -I$(CURDIR)/src \
    -I$(GRAYLIB_DIR)/src \
    -I$(YAMLGLIB_DIR)/src \
    --add-include-path=$(GRAYLIB_DIR)/build/gir \
    --add-include-path=$(YAMLGLIB_DIR)/build/release

# MCP GIR additions (when MCP=1)
ifeq ($(MCP),1)
GIR_SCANNER_FLAGS += \
    -I$(MCP_GLIB_DIR)/src \
    --pkg=libsoup-3.0 \
    -DLRG_ENABLE_MCP=1
endif

GIR_COMPILER_FLAGS := \
    --includedir=$(GRAYLIB_DIR)/build/gir \
    --includedir=$(YAMLGLIB_DIR)/build/release
ifeq ($(MCP),1)
GIR_COMPILER_FLAGS += --includedir=$(MCPGLIB_BUILDDIR)
endif
