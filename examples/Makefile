# examples/Makefile
#
# Copyright 2025 Zach Podbielniak
#
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Makefile for building libregnum example programs.

include ../config.mk

# The included makefiles define directory rules; make sure "make" builds the examples.
.DEFAULT_GOAL := all
include ../rules.mk

# Static linking mode (for shipping games)
# Usage: make STATIC=1
STATIC ?= 0

EXAMPLES_BUILDDIR := $(BUILDDIR)/examples
LIBREGNUM_LIB := ../$(LIBOUTDIR)/$(LIB_SHARED)

# Static library paths
LIBREGNUM_STATIC := ../$(LIBOUTDIR)/$(LIB_STATIC)
# GRAYLIB_STATIC, RAYLIB_STATIC and YAMLGLIB_STATIC come from config.mk: the
# submodules' own build directories natively, $(BUILDDIR)/deps/ for a cross
# target

EXAMPLE_CFLAGS := $(COMMON_CFLAGS) $(WARN_CFLAGS) $(OPT_CFLAGS)
EXAMPLE_CFLAGS += -I../src
EXAMPLE_CFLAGS += -I$(GRAYLIB_DIR)/src
EXAMPLE_CFLAGS += -I$(GRAYLIB_DIR)/deps/raylib/src
EXAMPLE_CFLAGS += -I$(YAMLGLIB_DIR)/src
EXAMPLE_CFLAGS += $(GLIB_CFLAGS)
# json-glib: <libregnum.h> exposes it through the editor server and control APIs
EXAMPLE_CFLAGS += $(JSON_CFLAGS)

# Platform-specific optional dependencies
ifeq ($(TARGET_PLATFORM),windows)
    # Windows: no libdex or GIR runtime available
else
    # Linux: add optional dependencies if available
    ifneq ($(shell $(PKG_CONFIG) --exists libdex-1 2>/dev/null && echo yes),)
        EXAMPLE_CFLAGS += $(shell $(PKG_CONFIG) --cflags libdex-1)
        EXAMPLE_OPT_LIBS += $(shell $(PKG_CONFIG) --libs libdex-1)
    endif
    ifneq ($(shell $(PKG_CONFIG) --exists girepository-2.0 2>/dev/null && echo yes),)
        EXAMPLE_CFLAGS += $(shell $(PKG_CONFIG) --cflags girepository-2.0)
    endif
endif

# Static linking: use pkg-config --static for full static builds
ifeq ($(STATIC),1)
    STATIC_GLIB_LIBS := $(shell $(PKG_CONFIG) --static --libs glib-2.0 gobject-2.0 gio-2.0 gmodule-2.0)
    STATIC_JSON_LIBS := $(shell $(PKG_CONFIG) --static --libs json-glib-1.0)
    STATIC_YAML_LIBS := $(shell $(PKG_CONFIG) --static --libs yaml-0.1)
    STATIC_SOUP_LIBS := $(shell $(PKG_CONFIG) --static --libs libsoup-3.0)
    ifneq ($(TARGET_PLATFORM),windows)
        ifneq ($(shell $(PKG_CONFIG) --exists libdex-1 2>/dev/null && echo yes),)
            STATIC_DEX_LIBS := $(shell $(PKG_CONFIG) --static --libs libdex-1)
        endif
        # Optional scripting backends (compiled into libregnum if available)
        ifneq ($(shell $(PKG_CONFIG) --exists luajit 2>/dev/null && echo yes),)
            STATIC_LUAJIT_LIBS := $(shell $(PKG_CONFIG) --static --libs luajit)
        endif
        ifneq ($(shell $(PKG_CONFIG) --exists python3-embed 2>/dev/null && echo yes),)
            STATIC_PYTHON_LIBS := $(shell $(PKG_CONFIG) --static --libs python3-embed)
        endif
        ifneq ($(shell $(PKG_CONFIG) --exists gjs-1.0 2>/dev/null && echo yes),)
            STATIC_GJS_LIBS := $(shell $(PKG_CONFIG) --static --libs gjs-1.0)
        endif
        ifneq ($(shell $(PKG_CONFIG) --exists girepository-2.0 2>/dev/null && echo yes),)
            STATIC_GI_LIBS := $(shell $(PKG_CONFIG) --static --libs girepository-2.0)
        endif
    endif
endif

ifeq ($(STATIC),1)
    # Static linking: no library paths needed, link .a files directly
    EXAMPLE_LDFLAGS :=
    ifeq ($(TARGET_PLATFORM),windows)
        EXAMPLE_LDFLAGS += -static
    else
        EXAMPLE_LDFLAGS += -static-libgcc
    endif
else
    # Default: statically link libregnum (graylib/raylib/yaml-glib already embedded).
    # System libraries (glib, etc.) remain dynamic.
    EXAMPLE_LDFLAGS :=
    ifeq ($(TARGET_PLATFORM),windows)
        # Windows: graylib/yaml-glib are still separate DLLs
        EXAMPLE_LDFLAGS += -L$(GRAYLIB_BUILDDIR)/lib
        EXAMPLE_LDFLAGS += -L$(YAMLGLIB_BUILDDIR)/$(DEP_BUILD_TYPE)
    endif
    ifeq ($(MCP),1)
        EXAMPLE_LDFLAGS += -L$(MCP_GLIB_DIR)/build
        ifneq ($(TARGET_PLATFORM),windows)
            EXAMPLE_LDFLAGS += -Wl,-rpath,'$$ORIGIN/../$(MCP_GLIB_DIR)/build'
        endif
    endif
endif

ifeq ($(STATIC),1)
    # Static linking: link .a files directly in dependency order
    # Allow multiple definitions for inline math functions from raylib/raymath.h
    EXAMPLE_LIBS := -Wl,--allow-multiple-definition
    EXAMPLE_LIBS += $(LIBREGNUM_STATIC)
    EXAMPLE_LIBS += $(GRAYLIB_STATIC)
    EXAMPLE_LIBS += $(YAMLGLIB_STATIC)
    EXAMPLE_LIBS += $(RAYLIB_STATIC)
    # System libraries (static via pkg-config)
    EXAMPLE_LIBS += $(STATIC_GLIB_LIBS) $(STATIC_JSON_LIBS) $(STATIC_YAML_LIBS) $(STATIC_SOUP_LIBS) $(STATIC_DEX_LIBS)
    EXAMPLE_LIBS += $(shell $(PKG_CONFIG) --static --libs sqlite3 openssl zlib libpq)
    EXAMPLE_LIBS += $(STATIC_LUAJIT_LIBS) $(STATIC_PYTHON_LIBS) $(STATIC_GJS_LIBS) $(STATIC_GI_LIBS)
    EXAMPLE_LIBS += $(FRIBIDI_LIBS)
    EXAMPLE_LIBS += -lm
    EXAMPLE_LIBS += $(PLATFORM_LIBS)
else
    # Default: statically link libregnum; system libs stay dynamic.
    # --allow-multiple-definition handles raylib inline math compiled into both
    # libregnum's objects and the example's translation unit via raymath.h.
    # DEP_LIBS covers all system deps libregnum was compiled against
    # (glib, dex, json-glib, libyaml, libsoup, luajit, python, gjs, gi).
    EXAMPLE_LIBS := -Wl,--allow-multiple-definition
    EXAMPLE_LIBS += $(LIBREGNUM_STATIC)
    EXAMPLE_LIBS += $(DEP_LIBS)
    EXAMPLE_LIBS += $(PLATFORM_LIBS)
    EXAMPLE_LIBS += $(EXAMPLE_OPT_LIBS)
    ifeq ($(TARGET_PLATFORM),windows)
        # Windows: graylib/yaml-glib are still separate DLLs
        EXAMPLE_LIBS += -lgraylib -lyaml-glib-1.0
    endif
endif

# Base examples (always built)
EXAMPLES := game-omnomagon game-taco-racing game-chocolate-chip-clicker game-tuktuk-derby render-yaml-santa render-yaml-taco-truck
EXAMPLES += game-settings-demo game-micro-tycoon game-effects-gallery game-dungeon-torch game-procgen-dungeon game-meta-arcade game-dlc-store
EXAMPLES += game-creature-collector game-vr-demo
EXAMPLES += game-deckbuilder-combat game-deckbuilder-poker
EXAMPLES += game-platformer-demo game-fps-demo
EXAMPLES += game-third-person-demo game-top-down-demo game-twin-stick-demo game-shmup-demo game-racing-3d-demo
EXAMPLES += game-touch-demo
EXAMPLES += mmo-simulation replay-demo netcode-demo lag-compensation-demo relay-demo
ifneq ($(TARGET_PLATFORM),windows)
EXAMPLES += mmo-server mmo-zone-worker
endif
EXAMPLES += example-chart-2d example-chart-3d
EXAMPLES += game-chair-simulator
EXAMPLES += reel-hello reel-showcase reel-captions-demo
EXAMPLES += skeleton2d-talking-head skeleton2d-shape-sheet
EXAMPLES += cookbook image-quality-showcase sdf-portrait frame-layout-poster
EXAMPLES += path-tracer-showcase
EXAMPLES += procedural-gallery
EXAMPLES += sprite-bake
EXAMPLES += studio-duck
EXAMPLES += sculpt-head
EXAMPLES += synthwave-song song-render song-import
EXAMPLES += ui-showcase game-ui-menu ui-theme-editor ui-studio ui-dnd ui-property-grid level-3d-runtime pbr-showcase realtime-showcase physics-sandbox game-showcase-3d
EXAMPLES += game-voxel-world
EXAMPLES += voxel-model-viewer
EXAMPLES += game-destruction
EXAMPLES += destruction-2d
EXAMPLES += destruction-builder
EXAMPLES += vehicle-damage
EXAMPLES += destruction-procgen
EXAMPLES += destruction-replication
EXAMPLES += destruction-fire
EXAMPLES += destruction-ai
EXAMPLES += cinematic-render
EXAMPLES += air-prototype
EXAMPLES += air-sound
EXAMPLES += air-range
EXAMPLES += binaural-demo
EXAMPLES += hrtf-fitting
EXAMPLES += one-bullet
EXAMPLES += ricochet
EXAMPLES += hammers
EXAMPLES += wound
EXAMPLES += wound-street
EXAMPLES += stumble
EXAMPLES += flesh
EXAMPLES += materials
EXAMPLES += house
EXAMPLES += air-storm
EXAMPLES += power-house
EXAMPLES += workshop-machines
EXAMPLES += wild-valley
EXAMPLES += village-day
EXAMPLES += air-layers
EXAMPLES += air-showcase
EXAMPLES += liquids liquid-mix surface-drops coat-water strands
EXAMPLES += condition
EXAMPLES += ageing
EXAMPLES += air-water
EXAMPLES += submarine
EXAMPLES += making
EXAMPLES += springs
EXAMPLES += corner-drift
EXAMPLES += winter-start
EXAMPLES += brake-failure
EXAMPLES += offroad-run
EXAMPLES += hike
EXAMPLES += brass
EXAMPLES += dirty-gun
EXAMPLES += training-yard
EXAMPLES += gel-test
EXAMPLES += hard-targets
EXAMPLES += armor-test
EXAMPLES += water-and-sand
EXAMPLES += campfire
EXAMPLES += smoke-screen
EXAMPLES += night-patrol
EXAMPLES += oil-well
EXAMPLES += house-fire
EXAMPLES += winch-out
EXAMPLES += convoy
EXAMPLES += tuning
EXAMPLES += bulldozer
EXAMPLES += excavator
EXAMPLES += tnt-craters
EXAMPLES += drag-race
EXAMPLES += crash-lab
EXAMPLES += crash-dummies
EXAMPLES += ground-look
EXAMPLES += cushions
EXAMPLES += bed
EXAMPLES += bedroom
EXAMPLES += softspeed
EXAMPLES += ocean
EXAMPLES += weight
EXAMPLES += cutscene-demo photoreal-game

# Editor standalone (only built when BUILD_EDITOR_UI=1)
ifeq ($(BUILD_EDITOR_UI),1)
EXAMPLES += editor-standalone editor-custom-panel
EXAMPLES += visual-script
endif

# Standalone parametric-CAD viewer (only built when CAD=1).  CAD_LIBS is
# appended to EXAMPLE_LIBS directly (after $(LIBREGNUM_STATIC)) so cad-glib
# resolves the references the libregnum CAD module makes into it.
ifeq ($(CAD),1)
EXAMPLES += lrg-cad-app
EXAMPLE_CFLAGS += $(CAD_CFLAGS)
EXAMPLE_LIBS += $(CAD_LIBS)
endif

# Video examples (only built when FFMPEG=1).  They drive the in-process
# LrgVideoPlayer decode backend; FFMPEG_LIBS must be on the link line because
# the static libregnum archive references libav* but does not carry it.
# reel-transition-demo uses the subprocess Reel path, but is grouped here as it
# is part of the video toolchain.
ifeq ($(FFMPEG),1)
EXAMPLES += video-player-example video-thumbnail video-to-gif reel-transition-demo
EXAMPLE_LIBS += $(FFMPEG_LIBS)
endif

# Scripted examples: native Linux only, and only for backends that are actually
# available (their headers in <libregnum.h> are gated on the same LRG_HAS_* flags).
ifneq ($(TARGET_PLATFORM),windows)
    ifeq ($(HAS_LUAJIT),1)
        EXAMPLES += scripted-lua-game
    endif
    ifeq ($(HAS_PYTHON),1)
        EXAMPLES += scripted-python-game scripted-python-gobject-game
    endif
    ifeq ($(HAS_GJS),1)
        EXAMPLES += scripted-gjs-game
    endif
endif

EXAMPLE_BINARIES := $(patsubst %,$(EXAMPLES_BUILDDIR)/%$(EXE_EXT),$(EXAMPLES))

# Examples link the static library: relink them whenever it changes
# (each per-example rule below has only its .c file as a prerequisite).
$(EXAMPLE_BINARIES): $(LIBREGNUM_STATIC)

# MinGW sysroot for Windows DLLs
MINGW_BIN := /usr/x86_64-w64-mingw32/sys-root/mingw/bin

.PHONY: all clean copy-dlls mods game-modules

ifeq ($(TARGET_PLATFORM),windows)
    ifeq ($(STATIC),1)
        # Static builds don't need DLLs
        all: $(EXAMPLE_BINARIES)
    else
        all: $(EXAMPLE_BINARIES) copy-dlls
    endif
else
    all: $(EXAMPLE_BINARIES)
endif

# Copy required DLLs for Windows builds
copy-dlls: | $(EXAMPLES_BUILDDIR)
ifeq ($(TARGET_PLATFORM),windows)
	$(call print_status,"Copying DLLs for Windows...")
	@cp ../$(LIBOUTDIR)/libregnum.dll $(EXAMPLES_BUILDDIR)/
	@cp $(GRAYLIB_BUILDDIR)/lib/graylib.dll $(EXAMPLES_BUILDDIR)/
	@cp $(YAMLGLIB_BUILDDIR)/$(DEP_BUILD_TYPE)/yaml-glib-1.0.dll $(EXAMPLES_BUILDDIR)/
	@cp $(MINGW_BIN)/libglib-2.0-0.dll $(EXAMPLES_BUILDDIR)/
	@cp $(MINGW_BIN)/libgobject-2.0-0.dll $(EXAMPLES_BUILDDIR)/
	@cp $(MINGW_BIN)/libgio-2.0-0.dll $(EXAMPLES_BUILDDIR)/
	@cp $(MINGW_BIN)/libgmodule-2.0-0.dll $(EXAMPLES_BUILDDIR)/
	@cp $(MINGW_BIN)/libintl-8.dll $(EXAMPLES_BUILDDIR)/
	@cp $(MINGW_BIN)/iconv.dll $(EXAMPLES_BUILDDIR)/
	@cp $(MINGW_BIN)/libpcre2-8-0.dll $(EXAMPLES_BUILDDIR)/
	@cp $(MINGW_BIN)/libffi-8.dll $(EXAMPLES_BUILDDIR)/
	@cp $(MINGW_BIN)/zlib1.dll $(EXAMPLES_BUILDDIR)/
	@cp $(MINGW_BIN)/libjson-glib-1.0-0.dll $(EXAMPLES_BUILDDIR)/
	@cp $(MINGW_BIN)/libyaml-0-2.dll $(EXAMPLES_BUILDDIR)/
	@cp $(MINGW_BIN)/libgcc_s_seh-1.dll $(EXAMPLES_BUILDDIR)/
	@cp $(MINGW_BIN)/libwinpthread-1.dll $(EXAMPLES_BUILDDIR)/
endif

$(EXAMPLES_BUILDDIR)/game-omnomagon$(EXE_EXT): game-omnomagon.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-taco-racing$(EXE_EXT): game-taco-racing.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-chocolate-chip-clicker$(EXE_EXT): game-chocolate-chip-clicker.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-tuktuk-derby$(EXE_EXT): game-tuktuk-derby.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/render-yaml-santa$(EXE_EXT): render-yaml-santa.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/render-yaml-taco-truck$(EXE_EXT): render-yaml-taco-truck.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/ui-showcase$(EXE_EXT): ui-showcase.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/ui-studio$(EXE_EXT): ui-studio.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/level-3d-runtime$(EXE_EXT): level-3d-runtime.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/air-prototype$(EXE_EXT): air-prototype.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/air-sound$(EXE_EXT): air-sound.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/air-range$(EXE_EXT): air-range.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/binaural-demo$(EXE_EXT): binaural-demo.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/hrtf-fitting$(EXE_EXT): hrtf-fitting.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/ricochet$(EXE_EXT): ricochet.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/one-bullet$(EXE_EXT): one-bullet.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/hammers$(EXE_EXT): hammers.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/house$(EXE_EXT): house.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/wound$(EXE_EXT): wound.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/wound-street$(EXE_EXT): wound-street.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/stumble$(EXE_EXT): stumble.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/flesh$(EXE_EXT): flesh.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/materials$(EXE_EXT): materials.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/power-house$(EXE_EXT): power-house.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/wild-valley$(EXE_EXT): wild-valley.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/village-day$(EXE_EXT): village-day.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/workshop-machines$(EXE_EXT): workshop-machines.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/air-storm$(EXE_EXT): air-storm.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/air-layers$(EXE_EXT): air-layers.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/air-showcase$(EXE_EXT): air-showcase.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/liquids$(EXE_EXT): liquids.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/weight$(EXE_EXT): weight.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/liquid-mix$(EXE_EXT): liquid-mix.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/strands$(EXE_EXT): strands.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/coat-water$(EXE_EXT): coat-water.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/surface-drops$(EXE_EXT): surface-drops.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/air-water$(EXE_EXT): air-water.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/submarine$(EXE_EXT): submarine.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/crash-lab$(EXE_EXT): crash-lab.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/crash-dummies$(EXE_EXT): crash-dummies.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/corner-drift$(EXE_EXT): corner-drift.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/winter-start$(EXE_EXT): winter-start.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/brake-failure$(EXE_EXT): brake-failure.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/offroad-run$(EXE_EXT): offroad-run.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/hike$(EXE_EXT): hike.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/brass$(EXE_EXT): brass.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/dirty-gun$(EXE_EXT): dirty-gun.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/training-yard$(EXE_EXT): training-yard.c lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/gel-test$(EXE_EXT): gel-test.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/hard-targets$(EXE_EXT): hard-targets.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/armor-test$(EXE_EXT): armor-test.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/water-and-sand$(EXE_EXT): water-and-sand.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/campfire$(EXE_EXT): campfire.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/smoke-screen$(EXE_EXT): smoke-screen.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/night-patrol$(EXE_EXT): night-patrol.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/oil-well$(EXE_EXT): oil-well.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/house-fire$(EXE_EXT): house-fire.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/winch-out$(EXE_EXT): winch-out.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/convoy$(EXE_EXT): convoy.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/tuning$(EXE_EXT): tuning.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/bulldozer$(EXE_EXT): bulldozer.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/excavator$(EXE_EXT): excavator.c lrg-example-drive.h lrg-example-film.h example-digger.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/tnt-craters$(EXE_EXT): tnt-craters.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/ground-look$(EXE_EXT): ground-look.c lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/drag-race$(EXE_EXT): drag-race.c lrg-example-drive.h lrg-example-film.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/springs$(EXE_EXT): springs.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/cushions$(EXE_EXT): cushions.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/bed$(EXE_EXT): bed.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/softspeed$(EXE_EXT): softspeed.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/bedroom$(EXE_EXT): bedroom.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/making$(EXE_EXT): making.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/condition$(EXE_EXT): condition.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/ageing$(EXE_EXT): ageing.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/ocean$(EXE_EXT): ocean.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/cinematic-render$(EXE_EXT): cinematic-render.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/cutscene-demo$(EXE_EXT): cutscene-demo.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/photoreal-game$(EXE_EXT): photoreal-game.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/pbr-showcase$(EXE_EXT): pbr-showcase.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/realtime-showcase$(EXE_EXT): realtime-showcase.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/physics-sandbox$(EXE_EXT): physics-sandbox.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-showcase-3d$(EXE_EXT): game-showcase-3d.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-voxel-world$(EXE_EXT): game-voxel-world.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-destruction$(EXE_EXT): game-destruction.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/destruction-2d$(EXE_EXT): destruction-2d.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/voxel-model-viewer$(EXE_EXT): voxel-model-viewer.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/visual-script$(EXE_EXT): visual-script.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/ui-dnd$(EXE_EXT): ui-dnd.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)
$(EXAMPLES_BUILDDIR)/ui-property-grid$(EXE_EXT): ui-property-grid.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-ui-menu$(EXE_EXT): game-ui-menu.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/ui-theme-editor$(EXE_EXT): ui-theme-editor.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-settings-demo$(EXE_EXT): game-settings-demo.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-micro-tycoon$(EXE_EXT): game-micro-tycoon.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-effects-gallery$(EXE_EXT): game-effects-gallery.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-dungeon-torch$(EXE_EXT): game-dungeon-torch.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-procgen-dungeon$(EXE_EXT): game-procgen-dungeon.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-meta-arcade$(EXE_EXT): game-meta-arcade.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-dlc-store$(EXE_EXT): game-dlc-store.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-vr-demo$(EXE_EXT): game-vr-demo.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-deckbuilder-combat$(EXE_EXT): game-deckbuilder-combat.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-deckbuilder-poker$(EXE_EXT): game-deckbuilder-poker.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-platformer-demo$(EXE_EXT): game-platformer-demo.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-fps-demo$(EXE_EXT): game-fps-demo.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-third-person-demo$(EXE_EXT): game-third-person-demo.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-top-down-demo$(EXE_EXT): game-top-down-demo.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-twin-stick-demo$(EXE_EXT): game-twin-stick-demo.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-shmup-demo$(EXE_EXT): game-shmup-demo.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-racing-3d-demo$(EXE_EXT): game-racing-3d-demo.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-touch-demo$(EXE_EXT): game-touch-demo.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/example-chart-2d$(EXE_EXT): example-chart-2d.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/example-chart-3d$(EXE_EXT): example-chart-3d.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/reel-hello$(EXE_EXT): reel-hello.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/reel-showcase$(EXE_EXT): reel-showcase.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

# Title sequence exercising the 0.13.5-0.13.9 reel fixes (blending, text
# alignment, parallel transitions, encoder fallback, raw-frame export)
$(EXAMPLES_BUILDDIR)/reel-captions-demo$(EXE_EXT): reel-captions-demo.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)
# Image-quality cookbook (docs/guides/image-cookbook.org): twelve headless
# reference scenes in one shared source, which tests/test-cookbook.c also
# compiles, plus the program that writes them as PNGs.
COOKBOOK_SOURCES := cookbook/cookbook.c cookbook/lrg-cookbook-scenes.c
$(EXAMPLES_BUILDDIR)/cookbook$(EXE_EXT): $(COOKBOOK_SOURCES) cookbook/lrg-cookbook-scenes.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$(COOKBOOK_SOURCES))
	@$(CC) $(EXAMPLE_CFLAGS) -std=gnu89 -o $@ $(COOKBOOK_SOURCES) $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

# Image-quality standalone examples (headless; docs/examples/*.org)
$(EXAMPLES_BUILDDIR)/image-quality-showcase$(EXE_EXT): image-quality-showcase.c | $(EXAMPLES_BUILDDIR)
	@$(CC) $(EXAMPLE_CFLAGS) -std=gnu89 -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/sdf-portrait$(EXE_EXT): sdf-portrait.c | $(EXAMPLES_BUILDDIR)
	@$(CC) $(EXAMPLE_CFLAGS) -std=gnu89 -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/path-tracer-showcase$(EXE_EXT): path-tracer-showcase.c | $(EXAMPLES_BUILDDIR)
	@$(CC) $(EXAMPLE_CFLAGS) -std=gnu89 -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/procedural-gallery$(EXE_EXT): procedural-gallery.c | $(EXAMPLES_BUILDDIR)
	@$(CC) $(EXAMPLE_CFLAGS) -std=gnu89 -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

# The duck in the top hat: one scene, every output of the studio modules
$(EXAMPLES_BUILDDIR)/studio-duck$(EXE_EXT): studio-duck.c | $(EXAMPLES_BUILDDIR)
	@$(CC) $(EXAMPLE_CFLAGS) -std=gnu89 -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

# A head sculpted from a ball in the loop of a game
$(EXAMPLES_BUILDDIR)/sculpt-head$(EXE_EXT): sculpt-head.c | $(EXAMPLES_BUILDDIR)
	@$(CC) $(EXAMPLE_CFLAGS) -std=gnu89 -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

# 3D models to pixel art sprite sheets (headless; docs/modules/atlas/sprite-baker.org)
$(EXAMPLES_BUILDDIR)/sprite-bake$(EXE_EXT): sprite-bake.c | $(EXAMPLES_BUILDDIR)
	@$(CC) $(EXAMPLE_CFLAGS) -std=gnu89 -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/frame-layout-poster$(EXE_EXT): frame-layout-poster.c | $(EXAMPLES_BUILDDIR)
	@$(CC) $(EXAMPLE_CFLAGS) -std=gnu89 -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

# "Neon Drive": a 2:40 synthwave song built with the music module, rendered
# and exported to every available audio format (no device, no data files)
$(EXAMPLES_BUILDDIR)/synthwave-song$(EXE_EXT): synthwave-song.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

# Makes a .rsong of a recording (tempo, bars, sections, optional transcription)
$(EXAMPLES_BUILDDIR)/song-import$(EXE_EXT): song-import.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

# Renders any .rsong (examples/data/music/*.rsong) to audio files
$(EXAMPLES_BUILDDIR)/song-render$(EXE_EXT): song-render.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/game-chair-simulator$(EXE_EXT): game-chair-simulator.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

# Creature Collector needs --export-dynamic so native mods can call game
# functions.  A Windows .exe has no dynamic symbol table to export into (the
# linker warns and ignores it): its mods cannot call back into the game.
ifeq ($(TARGET_PLATFORM),windows)
CREATURE_EXPORT_DYNAMIC :=
else
CREATURE_EXPORT_DYNAMIC := -Wl,--export-dynamic
endif
$(EXAMPLES_BUILDDIR)/game-creature-collector$(EXE_EXT): game-creature-collector.c creature-registry.h | $(EXAMPLES_BUILDDIR) mods
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) $(CREATURE_EXPORT_DYNAMIC) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/scripted-lua-game$(EXE_EXT): scripted-lua-game.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/scripted-python-game$(EXE_EXT): scripted-python-game.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/scripted-python-gobject-game$(EXE_EXT): scripted-python-gobject-game.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/scripted-gjs-game$(EXE_EXT): scripted-gjs-game.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

# Native mod shared libraries (Linux only)
MODS_DIR := mods
BONUS_CREATURES_MOD := $(MODS_DIR)/bonus-creatures/lib/libbonuscreatures.so

# Flags for building shared libraries
MOD_CFLAGS := $(EXAMPLE_CFLAGS) -fPIC
MOD_LDFLAGS := -shared -L../$(LIBOUTDIR)
MOD_LDFLAGS += -Wl,-rpath,'$$ORIGIN/../../../../$(LIBOUTDIR)'
MOD_LIBS := -l$(LIB_NAME) $(GLIB_LIBS)

# Build all mods
ifneq ($(TARGET_PLATFORM),windows)
mods: $(BONUS_CREATURES_MOD)
else
mods:
	@echo "Native mods not supported on Windows"
endif

# Bonus Creatures mod shared library
$(BONUS_CREATURES_MOD): $(MODS_DIR)/bonus-creatures/lib/libbonuscreatures.c creature-registry.h
	$(call print_compile,$<)
	@$(MKDIR_P) $(dir $@)
	@$(CC) $(MOD_CFLAGS) -o $@ $< $(MOD_LDFLAGS) $(MOD_LIBS)

# =============================================================================
# Game modules (.so) - a game built as a loadable module (LRG_DEFINE_GAME_MODULE)
# =============================================================================

GAME_MODULES_DIR := $(EXAMPLES_BUILDDIR)/modules
FPS_GAME_MODULE := $(GAME_MODULES_DIR)/libfpsdemo.so

# Reuse the example include/flags, add PIC + -DLRG_GAME_BUILD_MODULE (so the
# LRG_DEFINE_GAME_MODULE macro emits the exported entry symbol, not a main()),
# and export only that symbol. The module is deliberately NOT linked against
# libregnum: its libregnum symbols are left undefined and resolve at load time
# from whatever host loads it -- the shim's libregnum.so, or an embedding host
# that links libregnum statically and exports its symbols (e.g. emacs built with
# --export-dynamic). This keeps exactly one copy of the engine/GType registry in
# the process regardless of how the host links libregnum.
GM_CFLAGS := $(EXAMPLE_CFLAGS) $(GAME_MODULE_CFLAGS)
GM_LDFLAGS := $(GAME_MODULE_LDFLAGS) -Wl,--version-script=$(GAME_MODULE_MAP)
GM_LIBS := $(GLIB_LIBS)

ifneq ($(TARGET_PLATFORM),windows)
game-modules: $(FPS_GAME_MODULE)
else
game-modules:
	@echo "Game modules not supported on Windows"
endif

$(FPS_GAME_MODULE): game-fps-demo.c
	$(call print_compile,$<)
	@$(MKDIR_P) $(dir $@)
	@$(CC) $(GM_CFLAGS) -o $@ $< $(GM_LDFLAGS) $(GM_LIBS)

$(EXAMPLES_BUILDDIR)/editor-standalone$(EXE_EXT): editor-standalone.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/editor-custom-panel$(EXE_EXT): editor-custom-panel.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/lrg-cad-app$(EXE_EXT): lrg-cad-app.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/video-player-example$(EXE_EXT): video-player-example.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/video-thumbnail$(EXE_EXT): video-thumbnail.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/video-to-gif$(EXE_EXT): video-to-gif.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/reel-transition-demo$(EXE_EXT): reel-transition-demo.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

# The skeleton2d examples share the demo character (also compiled into
# tests/test-skeleton2d-character).
DEMO_CHARACTER_SRC := skeleton2d/lrg-demo-character.c
DEMO_CHARACTER_DEPS := $(DEMO_CHARACTER_SRC) skeleton2d/lrg-demo-character.h

$(EXAMPLES_BUILDDIR)/skeleton2d-talking-head$(EXE_EXT): skeleton2d-talking-head.c $(DEMO_CHARACTER_DEPS) | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -std=gnu89 -o $@ $< $(DEMO_CHARACTER_SRC) $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/skeleton2d-shape-sheet$(EXE_EXT): skeleton2d-shape-sheet.c $(DEMO_CHARACTER_DEPS) | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -std=gnu89 -o $@ $< $(DEMO_CHARACTER_SRC) $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR):
	@$(MKDIR_P) $@

clean:
	$(call print_status,"Cleaning examples...")
	@$(RM) $(EXAMPLE_BINARIES)
	@$(RM) $(EXAMPLES_BUILDDIR)/*.dll
	@$(RM) $(BONUS_CREATURES_MOD)
	@$(RM) $(FPS_GAME_MODULE)
	@if [ -d "$(GAME_MODULES_DIR)" ]; then rmdir --ignore-fail-on-non-empty "$(GAME_MODULES_DIR)"; fi
	@if [ -d "$(EXAMPLES_BUILDDIR)" ]; then rmdir --ignore-fail-on-non-empty "$(EXAMPLES_BUILDDIR)"; fi

# Headless MMO integration example; rebuild when its public API or archive changes.
$(EXAMPLES_BUILDDIR)/mmo-simulation$(EXE_EXT): mmo-simulation.c $(LIBREGNUM_STATIC) ../src/mmo/lrg-mmo-realm.h ../src/mmo/lrg-mmo-replicator.h ../src/mmo/lrg-mmo-store.h ../src/mmo/lrg-mmo-group.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -std=gnu89 -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

# Headless determinism / replay / rollback walkthrough (src/replay/).
$(EXAMPLES_BUILDDIR)/replay-demo$(EXE_EXT): replay-demo.c $(LIBREGNUM_STATIC) ../src/replay/lrg-simulation.h ../src/replay/lrg-replay.h ../src/replay/lrg-rollback-session.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -std=gnu89 -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

# Headless multiplayer walkthroughs: rollback membership, secure links, judging shots.
$(EXAMPLES_BUILDDIR)/netcode-demo$(EXE_EXT): netcode-demo.c $(LIBREGNUM_STATIC) ../src/replay/lrg-rollback-session.h ../src/replay/lrg-udp-transport.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -std=gnu89 -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/relay-demo$(EXE_EXT): relay-demo.c $(LIBREGNUM_STATIC) ../src/net/lrg-nat-traversal.h ../src/net/lrg-match-viewer.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -std=gnu89 -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/lag-compensation-demo$(EXE_EXT): lag-compensation-demo.c $(LIBREGNUM_STATIC) ../src/net/lrg-lag-compensator.h | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -std=gnu89 -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

# Linux reference host: TLS ingress, worker-thread persistence and loopback metrics.
$(EXAMPLES_BUILDDIR)/mmo-server$(EXE_EXT): mmo-server.c $(LIBREGNUM_STATIC) | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) $(SOUP_CFLAGS) -std=gnu89 -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

# Opt-in network integration test; never contacts a remote service.
.PHONY: check-mmo-server
check-mmo-server: $(EXAMPLES_BUILDDIR)/mmo-server$(EXE_EXT)
	python3 ../tests/check-mmo-server.py $<

$(EXAMPLES_BUILDDIR)/mmo-zone-worker$(EXE_EXT): mmo-zone-worker.c $(LIBREGNUM_STATIC) | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -std=gnu89 -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

.PHONY: check-mmo-failover check-mmo-load
check-mmo-failover: $(EXAMPLES_BUILDDIR)/mmo-zone-worker$(EXE_EXT)
	python3 ../tests/check-mmo-failover.py $<
check-mmo-load: $(EXAMPLES_BUILDDIR)/mmo-server$(EXE_EXT)
	python3 ../tests/check-mmo-load.py $<

$(EXAMPLES_BUILDDIR)/destruction-builder$(EXE_EXT): destruction-builder.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/destruction-ai$(EXE_EXT): destruction-ai.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/destruction-fire$(EXE_EXT): destruction-fire.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/destruction-replication$(EXE_EXT): destruction-replication.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/destruction-procgen$(EXE_EXT): destruction-procgen.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)

$(EXAMPLES_BUILDDIR)/vehicle-damage$(EXE_EXT): vehicle-damage.c | $(EXAMPLES_BUILDDIR)
	$(call print_compile,$<)
	@$(CC) $(EXAMPLE_CFLAGS) -o $@ $< $(EXAMPLE_LDFLAGS) $(EXAMPLE_LIBS)
