ZIP_URL  := https://archive.org/download/warcraft-iii-installer-enus/Warcraft-III-1.29.2-enUS.zip
ZIP_FILE := Warcraft-III-1.29.2-enUS.zip
DATA_DIR := data

WC3DATA  := data/Warcraft\ III
DEMODATA := data/Warcraft3demo
MPQ      := $(WC3DATA)/War3.mpq
MAP      := Maps/Campaign/Human02.w3m

WC3_DIR := games/warcraft-3
WC3_JASS_DIR := $(WC3_DIR)/jass
WC3_SHEET_DIR := $(WC3_DIR)/sheet
WC3_TEST_DIR := $(WC3_DIR)/tests
WC3_GAME_DIR := $(WC3_DIR)/game

WC3_CFLAGS := $(CFLAGS) -I$(WC3_DIR) -I$(WC3_DIR)/common -I$(WC3_DIR)/game -I$(WC3_DIR)/game/api -I$(WC3_DIR)/game/skills -DWC3 -DUSE_FOGOFWAR -DBZ_GAME=\"warcraft-3\"

# EOS is proprietary and supplied by the developer; SDK-free builds remain supported.
EOS ?= 0
ifeq ($(filter $(EOS),0 1),)
$(error EOS must be 0 or 1)
endif
EOS_SDK_ROOT ?= data/eos/SDK
WC3_EOS_CFLAGS :=
WC3_EOS_LIBS :=
WC3_EOS_RUNTIME :=
EOS_CONFIG_FILE ?=
EOS_CODESIGN_IDENTITY ?= -
EOS_RUNTIME_SIGN :=
ifeq ($(EOS),1)
ifeq ($(wildcard $(EOS_SDK_ROOT)/Include/eos_sdk.h),)
$(error EOS=1 requires the C SDK at EOS_SDK_ROOT=$(EOS_SDK_ROOT))
endif
WC3_EOS_CFLAGS := -DBZ_EOS -I$(EOS_SDK_ROOT)/Include
ifeq ($(OS),Windows_NT)
EOS_RUNTIME_NAME := EOSSDK-Win64-Shipping.dll
EOS_RUNTIME_DIR := $(BIN_DIR)
WC3_EOS_LIBS := -L$(EOS_SDK_ROOT)/Bin -l:$(EOS_RUNTIME_NAME)
else ifeq ($(UNAME_S),Darwin)
EOS_RUNTIME_NAME := libEOSSDK-Mac-Shipping.dylib
EOS_RUNTIME_DIR := $(LIB_DIR)
WC3_EOS_LIBS := -L$(EOS_SDK_ROOT)/Bin -lEOSSDK-Mac-Shipping
WC3_EOS_LIBS += -framework CoreFoundation
# Sign the build copy; preserve the SDK archive and its original library.
EOS_RUNTIME_SIGN := codesign --force --sign '$(EOS_CODESIGN_IDENTITY)'
else ifeq ($(UNAME_S),Linux)
EOS_RUNTIME_DIR := $(LIB_DIR)
ifeq ($(shell uname -m),aarch64)
EOS_RUNTIME_NAME := libEOSSDK-LinuxArm64-Shipping.so
WC3_EOS_LIBS := -L$(EOS_SDK_ROOT)/Bin -lEOSSDK-LinuxArm64-Shipping
else
EOS_RUNTIME_NAME := libEOSSDK-Linux-Shipping.so
WC3_EOS_LIBS := -L$(EOS_SDK_ROOT)/Bin -lEOSSDK-Linux-Shipping
endif
else
$(error EOS=1 is supported on macOS, Linux and Windows x64)
endif
WC3_EOS_RUNTIME := $(EOS_RUNTIME_DIR)/$(EOS_RUNTIME_NAME)
$(WC3_EOS_RUNTIME): $(EOS_SDK_ROOT)/Bin/$(EOS_RUNTIME_NAME) | $(EOS_RUNTIME_DIR)
	@rm -f $@
	@$(if $(EOS_RUNTIME_SIGN),cat $< > $@,cp $< $@)
	@$(if $(EOS_RUNTIME_SIGN),$(EOS_RUNTIME_SIGN) $@,true)
endif

# Bundle a restricted player credential only when explicitly supplied by packaging.
.PHONY: install-eos-config
install-eos-config: install-share
ifeq ($(EOS),1)
ifneq ($(EOS_CONFIG_FILE),)
	@test -f '$(EOS_CONFIG_FILE)' || { echo 'EOS_CONFIG_FILE does not exist' >&2; exit 1; }
	@cp '$(EOS_CONFIG_FILE)' $(SHARE_INSTALL)/warcraft-3/eos.cfg
endif
endif

# Rebuild executables when changing SDK mode even when source timestamps are unchanged.
EOS_BUILD_CONFIG := $(BIN_DIR)/.eos-build-config
.PHONY: eos-build-config-force
$(EOS_BUILD_CONFIG): eos-build-config-force | $(BIN_DIR)
	@echo '$(EOS) $(abspath $(EOS_SDK_ROOT)) $(EOS_CODESIGN_IDENTITY)' > $@.tmp
	@cmp -s $@.tmp $@ || cp $@.tmp $@
	@rm -f $@.tmp
ifeq ($(EOS),1)
$(WC3_EOS_RUNTIME): $(EOS_BUILD_CONFIG)
endif

# Changing optional module flags must invalidate both normal and test libraries.
WC3_SC2API_BUILD_CONFIG := $(LIB_DIR)/.wc3-sc2api-build-config
.PHONY: wc3-sc2api-build-config-force
$(WC3_SC2API_BUILD_CONFIG): wc3-sc2api-build-config-force | $(LIB_DIR)
	@echo '$(SC2API) $(PROTOBUF) $(WC3_SC2API_CFLAGS) $(WC3_PROTOBUF_LIBS)' > $@.tmp
	@cmp -s $@.tmp $@ || cp $@.tmp $@
	@rm -f $@.tmp

# Optional long-form media support (pre-rendered movies and background music).
# Keep the dependency surface to the five FFmpeg libraries required for container
# demux, decode, pixel conversion and audio resampling.
# Windows builds enable it by default when the MSYS2 FFmpeg packages are present,
# so local builds keep movie/music playback; pass FFMPEG=0 to build without it.
FFMPEG_PKGS := libavformat libavcodec libavutil libswscale libswresample
ifeq ($(OS),Windows_NT)
FFMPEG ?= $(shell pkg-config --exists $(FFMPEG_PKGS) 2>/dev/null && echo 1 || echo 0)
else
FFMPEG ?= 0
endif
WC3_FFMPEG_LIBS :=
ifeq ($(FFMPEG),1)
ifeq ($(shell pkg-config --exists $(FFMPEG_PKGS) && echo yes),)
$(error FFMPEG=1 requires pkg-config packages: $(FFMPEG_PKGS). On MSYS2 install mingw-w64-x86_64-ffmpeg and mingw-w64-x86_64-pkgconf, or pass FFMPEG=0)
endif
WC3_CFLAGS += -DBZ_FFMPEG $(shell pkg-config --cflags $(FFMPEG_PKGS))
WC3_FFMPEG_LIBS := $(shell pkg-config --libs $(FFMPEG_PKGS))
endif

# Optional SC2API compatibility core. This remains game-module-owned: enabling
# it must not add Warcraft-specific branches to the generic engine/server.
# Protobuf is an independent opt-in dependency: SC2API=1 builds the internal
# compatibility/adaptation and wire layers without requiring libprotobuf-c,
# while PROTOBUF=1 enables optional protobuf tooling/linkage.
# Default builds probe for neither feature nor dependency.
SC2API ?= 0
PROTOBUF ?= 0
SC2API_PROTO_DIR ?=
SC2API_PROTO_GEN_DIR := build/generated/wc3-sc2api/protocol
SC2API_C_GEN_DIR := build/generated/wc3-sc2api/c
PROTOC_C ?= protoc-c
WC3_SC2API_CFLAGS :=
WC3_PROTOBUF_LIBS :=

ifeq ($(filter $(SC2API),0 1),)
$(error SC2API must be 0 or 1)
endif
ifeq ($(filter $(PROTOBUF),0 1),)
$(error PROTOBUF must be 0 or 1)
endif
ifeq ($(SC2API),1)
WC3_SC2API_CFLAGS += -DWC3_SC2API
endif
ifeq ($(PROTOBUF),1)
PROTOBUF_PKG := libprotobuf-c
ifeq ($(shell pkg-config --exists $(PROTOBUF_PKG) && echo yes),)
$(error PROTOBUF=1 requires pkg-config package: $(PROTOBUF_PKG))
endif
WC3_SC2API_CFLAGS += -DWC3_PROTOBUF $(shell pkg-config --cflags $(PROTOBUF_PKG))
WC3_PROTOBUF_LIBS := $(shell pkg-config --libs $(PROTOBUF_PKG))
endif

ifeq ($(WC3_FOW_PACKED_MASK),1)
WC3_CFLAGS += -DWC3_FOW_PACKED_MASK
endif
ifeq ($(WC3_DEBUG_GLUE),1)
	WC3_CFLAGS += -DWC3_DEBUG_GLUE
endif
ifeq ($(WC3_DEBUG_ROUTING),1)
	WC3_CFLAGS += -DWC3_DEBUG_ROUTING
endif
ifeq ($(WC3_DEBUG_AI),1)
	WC3_CFLAGS += -DWC3_DEBUG_AI
endif
ifeq ($(WC3_TRACE_AI),1)
	WC3_CFLAGS += -DWC3_TRACE_AI
endif
ifeq ($(WC3_DEBUG_BUILD),1)
	WC3_CFLAGS += -DWC3_DEBUG_BUILD
endif
ifeq ($(WC3_DEBUG_BLIGHT),1)
	WC3_CFLAGS += -DWC3_DEBUG_BLIGHT
endif
ifeq ($(WC3_DEBUG_CANNIBALIZE),1)
	WC3_CFLAGS += -DWC3_DEBUG_CANNIBALIZE
endif
ifeq ($(WC3_DEBUG_TIMERDIALOG),1)
	WC3_CFLAGS += -DWC3_DEBUG_TIMERDIALOG
endif
WC3_FDF_CFLAGS := $(WC3_CFLAGS) -DSTB_FDF_IMPLEMENTATION -DSTB_FDF_GLOBALS
WC3_GAME_CFLAGS := $(WC3_FDF_CFLAGS) $(WC3_SC2API_CFLAGS)
WC3_COMMON_SRCS := $(shell find $(WC3_DIR)/common -name '*.c' 2>/dev/null | sort)
MENU_HEADERS := $(shell find $(WC3_DIR)/menu -name '*.h' | sort) client/menu.h

JASS_LIB     := $(LIB_DIR)/libjass$(LIB_EXT)
SHEET_LIB    := $(LIB_DIR)/libsheet$(LIB_EXT)
RENDERER_LIB := $(LIB_DIR)/librenderer$(LIB_EXT)
GAME_LIB     := $(LIB_DIR)/libgame$(LIB_EXT)
$(GAME_LIB): $(WC3_SC2API_BUILD_CONFIG)
MENU_LIB       := $(LIB_DIR)/libmenu$(LIB_EXT)
BINARY       := $(BIN_DIR)/openwarcraft3$(EXE_EXT)
MPQ_TEST     := $(BIN_DIR)/test_mpq_compat$(EXE_EXT)

JASS_BIN := $(BIN_DIR)/jass$(EXE_EXT)

build: wc3-build
wc3-build: shared jass sheet renderer game menu openwarcraft3 tools jass-tool
jass-tool: $(JASS_BIN)
jass:        $(JASS_LIB)
sheet:       $(SHEET_LIB)
renderer:    $(RENDERER_LIB)
game:        $(GAME_LIB)
menu:          $(MENU_LIB)
openwarcraft3: $(BINARY) install-eos-config

run: $(BINARY) install-share
	$(BINARY) -data $(WC3DATA) -tft

run-roc: $(BINARY) install-share
	$(BINARY) -data $(WC3DATA)

run-demo: $(BINARY) install-share
	$(BINARY) -data $(DEMODATA)

run-map: $(BINARY) install-share
	$(BINARY) -data $(WC3DATA) +map "$(MAP)"

dump-wc3-jass: mpqtool
	@python3 tools/export_wc3_jass.py --mpq "$(subst \,,$(MPQ))" --mpqtool "$(BIN_DIR)/mpqtool$(EXE_EXT)" --output data/maps

WC3_AUDIT_ARGS ?=
audit-wc3-maps: $(BINARY) mpqtool
	python3 tools/wc3_map_audit.py --data "$(subst \,,$(WC3DATA))" --binary "$(BINARY)" --mpqtool "$(BIN_DIR)/mpqtool$(EXE_EXT)" --rerun-crashes $(WC3_AUDIT_ARGS)

test-wc3-map-audit:
	python3 tests/test_wc3_map_audit.py

WC3_HERO_SAVELOAD_ARGS ?=
audit-wc3-hero-saveload: $(BINARY) mpqtool
	python3 tools/wc3_hero_saveload_audit.py --data "$(subst \,,$(WC3DATA))" --binary "$(BINARY)" --mpqtool "$(BIN_DIR)/mpqtool$(EXE_EXT)" $(WC3_HERO_SAVELOAD_ARGS)

test-wc3-hero-saveload-audit:
	python3 tests/test_wc3_hero_saveload_audit.py

TRACE_FILE := build/profile-map.trace

profile-map: $(BINARY) xctraceprof
	xctrace record --template "Time Profiler" --time-limit 20s \
		--output $(TRACE_FILE) \
		--launch -- $(BINARY) -data $(WC3DATA) -tft +map "$(MAP)"
	xctrace export --input $(TRACE_FILE) \
		--xpath '/trace-toc/run[@number="1"]/data/table[@schema="time-profile"]' \
		> build/time-profile.xml
	$(BIN_DIR)/xctraceprof --window 3:20 --top 40 build/time-profile.xml

# Headless launcher, campaign catalog, and binding-generator checks.
test-render-harness: fdfbindgen mpqtool
	python3 tools/test_list_setup_mpq.py
	python3 tests/test_parity_launcher.py
	python3 tests/test_parity_drive.py
	python3 tests/test_parity_maps.py
	python3 tests/test_fdfbindgen.py

.PHONY: test-eos-release
test-eos-release:
	python3 tests/test_eos_acceptance_runner.py
	python3 tests/test_eos_release.py

.PHONY: test-linux-media-release
test-linux-media-release:
	python3 tests/test_linux_media_release.py

.PHONY: test-windows-bundle
test-windows-bundle:
	python3 tests/test_windows_bundle.py

# Golden-image render regression test (deterministic MDX renders vs committed
# references). Requires a display/GL, so it is opt-in and NOT part of `make test`
# (CI is headless). Run locally after renderer changes.
test-render-golden: mdxtool imgdiff
	@tools/parity/render_golden.sh --data "$(subst \,,$(WC3DATA))"

update-render-golden: mdxtool imgdiff
	@tools/parity/render_golden.sh --data "$(subst \,,$(WC3DATA))" --update

# jass — standalone JASS interpreter (no renderer/game/SDL2 needed)
$(JASS_BIN): tools/jass.c $(TOOL_DEPS) | $(BIN_DIR) $(SHARED_LIB) $(JASS_LIB) $(SHEET_LIB)
	@echo "[jass-tool]"
	@$(CC) $(WC3_CFLAGS) -DTOOL_COMMON_NO_MPQ -o $@ tools/jass.c \
		$(RPATH) $(LDFLAGS) -lsheet -lshared -ljass -lm

$(MPQ_TEST): $(WC3_TEST_DIR)/test_mpq_compat.c common/mpq.c common/mpq.h vendor/blast/blast.c vendor/blast/blast.h | $(BIN_DIR)
	@echo "[mpq-compat-test]"
	@$(CC) $(CFLAGS) -DMPQ_TEST_API -o $@ $(WC3_TEST_DIR)/test_mpq_compat.c common/mpq.c vendor/blast/blast.c -lm -lz

# jass.h includes g_local.h: stale edict/client offsets break player-local ESC cleanup after contract changes.
JASS_HEADERS := $(COMMON_HEADERS) $(CLIENT_HEADERS) $(shell find $(WC3_GAME_DIR) $(WC3_DIR)/common server shared -name '*.h')
$(eval $(call unity_lib_schema,$(JASS_LIB),$(SHARED_LIB) $(JASS_HEADERS) $(shell find $(WC3_JASS_DIR) -name '*.c' -o -name '*.h'),jass,$(WC3_JASS_DIR),,$(WC3_CFLAGS),,-lshared -lm))
$(eval $(call src_lib_schema,$(SHEET_LIB),$(WC3_SHEET_DIR)/parser.c $(WC3_SHEET_DIR)/sheet.c common/common.h,sheet,$(CFLAGS),$(WC3_SHEET_DIR)/parser.c $(WC3_SHEET_DIR)/sheet.c,))
$(eval $(call unity_lib_schema,$(RENDERER_LIB),$(RENDERER_BASE_DEPS) $(SHEET_LIB) $(call CSRC,renderer $(WC3_DIR)/renderer),renderer,renderer $(WC3_DIR)/renderer,,$(WC3_CFLAGS),common/mpq.c,$(RENDERER_SHARED_LIBS) -lsheet))
$(eval $(call unity_lib_schema,$(GAME_LIB),$(GAME_BASE_DEPS) $(JASS_LIB) $(SHEET_LIB) $(WORLD_CORE_SRCS) $(WC3_COMMON_SRCS) $(call CSRC,$(WC3_GAME_DIR)),game,$(WC3_GAME_DIR) $(WC3_DIR)/common,! -name 'world_w3.c',$(WC3_GAME_CFLAGS),common/mpq.c,-lsheet -lshared -ljass $(LIBS) $(WC3_PROTOBUF_LIBS) -lm -lz))
$(eval $(call unity_lib_schema,$(MENU_LIB),$(UI_BASE_DEPS) $(MENU_HEADERS) common/mpq.c common/mpq.h $(WC3_COMMON_SRCS) $(call CSRC,$(WC3_DIR)/menu),menu,$(WC3_DIR)/menu $(WC3_DIR)/common,! -name 'world_w3.c',$(WC3_FDF_CFLAGS),common/mpq.c,-lshared -lsheet -lm -lz))
# The remote client loads collision data before any game imports exist; compile its format reader into the engine.
$(eval $(call app_schema,$(BINARY),$(SHARED_LIB) $(JASS_LIB) $(SHEET_LIB) $(GAME_LIB) $(RENDERER_LIB) $(MENU_LIB) $(WC3_EOS_RUNTIME) $(EOS_BUILD_CONFIG) $(APP_SRCS) $(WC3_COMMON_SRCS) $(CLIENT_HEADERS) $(COMMON_HEADERS),openwarcraft3,$(WC3_FDF_CFLAGS) $(WC3_EOS_CFLAGS) -DBZ_CLIENT_WORLD,-lsheet -lshared -ljass -lgame -lrenderer -lmenu $(LIBS) $(WC3_FFMPEG_LIBS) $(WC3_EOS_LIBS) -lz,$(WC3_DIR)/common/world_w3.c))

# ---------------------------------------------------------------------------
# In-engine tests (see CONTRIBUTING.md)
#
# The game module is rebuilt with -DBZ_TESTS so that TEST() blocks under
# games/warcraft-3/game/tests/ are compiled in and self-register.  A dedicated
# openwarcraft3-tests binary links that variant and boots headless:
#   openwarcraft3-tests -data <wc3data> +dedicated 1 +test '<pattern>'
# The test registry lives in libshared, so the game module's constructors and
# the engine's `test` command share one instance.  Production `make` never
# defines BZ_TESTS, so the shipped game module contains no test code.
# ---------------------------------------------------------------------------
GAME_WC3_TEST_LIB := $(LIB_DIR)/libgame-wc3-test$(LIB_EXT)
WC3_TEST_BINARY   := $(BIN_DIR)/openwarcraft3-tests$(EXE_EXT)
$(GAME_WC3_TEST_LIB): $(WC3_SC2API_BUILD_CONFIG)
$(WC3_TEST_BINARY): tests/online_acceptance.h $(WC3_TEST_DIR)/online_gameplay.h

$(eval $(call unity_lib_schema,$(GAME_WC3_TEST_LIB),$(GAME_BASE_DEPS) $(JASS_LIB) $(SHEET_LIB) $(WORLD_CORE_SRCS) $(WC3_COMMON_SRCS) $(call CSRC,$(WC3_GAME_DIR)),game-wc3-test,$(WC3_GAME_DIR) $(WC3_DIR)/common,! -name 'world_w3.c',$(WC3_GAME_CFLAGS) -DBZ_TESTS,common/mpq.c,-lsheet -lshared -ljass $(LIBS) $(WC3_PROTOBUF_LIBS) -lm -lz))
$(eval $(call app_schema,$(WC3_TEST_BINARY),$(SHARED_LIB) $(JASS_LIB) $(SHEET_LIB) $(GAME_WC3_TEST_LIB) $(RENDERER_LIB) $(MENU_LIB) $(WC3_EOS_RUNTIME) $(EOS_BUILD_CONFIG) $(APP_SRCS) $(WC3_COMMON_SRCS) $(CLIENT_HEADERS) $(COMMON_HEADERS) $(WC3_TEST_DIR)/test_coordinates.c $(WC3_TEST_DIR)/test_map_launch.c,openwarcraft3-tests,$(WC3_FDF_CFLAGS) $(WC3_EOS_CFLAGS) -DBZ_CLIENT_WORLD -DBZ_TESTS,-lsheet -lshared -ljass -lgame-wc3-test -lrenderer -lmenu $(LIBS) $(WC3_FFMPEG_LIBS) $(WC3_EOS_LIBS) -lz,$(WC3_DIR)/common/world_w3.c $(WC3_TEST_DIR)/test_coordinates.c $(WC3_TEST_DIR)/test_map_launch.c))

openwarcraft3-tests: $(WC3_TEST_BINARY)

test-jass-rawcodes: $(WC3_TEST_BINARY) test-assets
	python3 tests/test_jass_rawcodes.py
	$(WC3_TEST_BINARY) -data $(TESTS_DIR) +dedicated 1 +set jass_test Scripts/test_host_rawcodes.j +com_frame_limit 10

.PHONY: test-eos-service
ifeq ($(EOS),1)
test-eos-service: $(WC3_TEST_BINARY) test-assets
	$(WC3_TEST_BINARY) -data $(TESTS_DIR) +dedicated 1 +test 'online_service.*'
else
test-eos-service:
	@echo 'test-eos-service requires EOS=1 and EOS_SDK_ROOT pointing to the C SDK' >&2
	@exit 1
endif

WC3_PATTERN ?= *
# The engine suite runs once per data variant; each variant is split round-robin into
# WC3_TEST_SHARDS processes (TEST_SHARD=index/count) so the shards share the -j job slots.
WC3_TEST_SHARDS ?= 4
WC3_TEST_SHARD_IDS := $(wordlist 1,$(WC3_TEST_SHARDS),0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15)
WC3_ENGINE_SHARDS := $(foreach v,classic tft,$(addprefix test-wc3-engine-$(v)-,$(WC3_TEST_SHARD_IDS)))
.PHONY: test-wc3-engine $(WC3_ENGINE_SHARDS)
test-wc3-engine: $(WC3_ENGINE_SHARDS)
$(WC3_ENGINE_SHARDS): test-wc3-engine-%: $(WC3_TEST_BINARY) test-assets | $(TEST_JUNIT_DIR)
	TEST_SHARD="$(lastword $(subst -, ,$*))/$(WC3_TEST_SHARDS)" TEST_JUNIT="$(TEST_JUNIT_DIR)/test-wc3-engine-$*.xml" TEST_JUNIT_SUITE="test-wc3-engine-$*" \
		$(WC3_TEST_BINARY) -data $(TESTS_DIR) $(if $(filter tft-%,$*),-tft) +dedicated 1 +test '$(WC3_PATTERN)'

.PHONY: test-client-camera
test-client-camera: $(WC3_TEST_BINARY) test-assets | $(TEST_JUNIT_DIR)
	TEST_JUNIT="$(TEST_JUNIT_DIR)/test-client-camera.xml" TEST_JUNIT_SUITE="test-client-camera" $(WC3_TEST_BINARY) -data $(TESTS_DIR) +dedicated 1 +test 'client_camera.*' +com_frame_limit 100

# process_ suites load whole maps through SV_Map and own their process, so a
# `*` run skips them; each launch path runs in its own process here.
.PHONY: test-wc3-map-launch
test-wc3-map-launch: $(WC3_TEST_BINARY) test-assets | $(TEST_JUNIT_DIR)
	TEST_JUNIT="$(TEST_JUNIT_DIR)/test-wc3-map-launch-lobby.xml" TEST_JUNIT_SUITE="test-wc3-map-launch-lobby" $(WC3_TEST_BINARY) -data $(TESTS_DIR) +dedicated 1 +test 'process_map_launch.lobby*'
	TEST_JUNIT="$(TEST_JUNIT_DIR)/test-wc3-map-launch-direct.xml" TEST_JUNIT_SUITE="test-wc3-map-launch-direct" $(WC3_TEST_BINARY) -data $(TESTS_DIR) +dedicated 1 +test 'process_map_launch.direct*'
	TEST_JUNIT="$(TEST_JUNIT_DIR)/test-wc3-host-disconnect.xml" TEST_JUNIT_SUITE="test-wc3-host-disconnect" $(WC3_TEST_BINARY) -data $(TESTS_DIR) +dedicated 1 +test 'process_client_session.host_disconnect*'
	TEST_JUNIT="$(TEST_JUNIT_DIR)/test-wc3-quit-disconnect.xml" TEST_JUNIT_SUITE="test-wc3-quit-disconnect" $(WC3_TEST_BINARY) -data $(TESTS_DIR) +dedicated 1 +test 'process_client_session.quit*'

.PHONY: test-jass-build
test-jass-build: $(JASS_LIB)
	+@sh tests/test_jass_build.sh $(JASS_LIB)

# ---------------------------------------------------------------------------
# Standalone test binaries — tests that don't need the full game module.
# In-engine tests live in games/warcraft-3/game/tests/t_*.c and run via
# `+dedicated 1 +test 'wc3_*'` (see test-wc3-engine target).
# ---------------------------------------------------------------------------

# Common flags for standalone test binaries.
TEST_CFLAGS := $(WC3_CFLAGS) -DTOOL_COMMON_NO_MPQ -Itests -I$(WC3_TEST_DIR) -Ishared -Ishared/types -Iserver -Icommon -Iclient
TEST_MENU_CFLAGS := $(TEST_CFLAGS) -I$(WC3_DIR)/menu
ifeq ($(UNAME_S),Darwin)
TEST_GC_SECTIONS := -Wl,-dead_strip
else
TEST_GC_SECTIONS := -Wl,--gc-sections
endif

TEST_UI_SRCS := \
	$(WC3_TEST_DIR)/test_menu_fdf.c \
	$(WC3_TEST_DIR)/test_menu_oracle.c \
	$(WC3_TEST_DIR)/stb_fdf_impl.c \
	tests/test_tool_common.c

TEST_JOBS ?= 16

# Menu oracle tests invoke this executable even when fixture archives are warm.
test-menu: $(BIN_DIR)/mdxtool$(EXE_EXT)

# TODO: Re-enable test-browser in the default suite after a future PR validates it in CI.
TEST_BROWSER_SUITE := # test-browser
 test: $(SHARED_LIB) $(JASS_LIB) $(SHEET_LIB) | $(BIN_DIR) $(TEST_JUNIT_DIR)
	@rm -f $(TEST_JUNIT_DIR)/*.xml
	@# Run independent suites concurrently while preserving recursive-make failure propagation.
	@$(MAKE) -j$(TEST_JOBS) test-core test-eos-release test-linux-media-release test-windows-bundle test-menu-boundary test-game-abi-boundary test-assets test-gl-shader test-commands test-jass-build test-test-build test-galaxy test-server-net test-sound test-music-mp3 test-wc3-iso-import \
		$(TEST_BROWSER_SUITE) \
		test-renderer-model test-mdx-geoset test-mdx-ui test-mdx-texture test-renderer-view test-renderer-frame test-renderer-font test-renderer-shadows test-ui-canvas test-sc2 test-wow-appearance \
		test-wow-engine test-wow-game test-wow-entities test-wow-abilities test-wow-menu \
		test-wow-wmo test-menu test-wc3-engine test-wc3-map-launch test-client-camera test-wc3-hero-saveload-audit test-jass-rawcodes test-render-harness test-mpq-compression

# Lossy 33.6 kbps modem simulation; kept off the default `make test` critical path (the `stress_` suites skip a `*` run).
.PHONY: test-stress
test-stress: $(BIN_DIR)/test_server_net$(EXE_EXT) test-assets | $(TEST_JUNIT_DIR)
	@TEST_JUNIT="$(TEST_JUNIT_DIR)/test-stress.xml" TEST_JUNIT_SUITE="test-stress" $(BIN_DIR)/test_server_net 'stress_net.*'

$(eval $(call test_schema,test-core,$(SHARED_LIB) $(SHEET_LIB),$(TEST_CFLAGS) -DBZ_TESTS,$(BIN_DIR)/test_openwarcraft3$(EXE_EXT),tests/test_runner.c tests/test_compat.c tests/test_net.c tests/test_online_packet.c tests/test_tool_common.c $(WC3_TEST_DIR)/test_client_stubs.c $(WC3_TEST_DIR)/test_control_groups.c $(WC3_TEST_DIR)/test_client_canvas.c $(WC3_TEST_DIR)/test_keys.c common/net.c common/msg.c common/online_packet.c client/keys.c client/cl_control_groups.c client/cl_parse.c client/cl_configstrings.c client/cl_scrn.c client/cl_minimap.c client/cl_layout.c client/cl_window.c client/cl_canvas.c,-lsheet -lshared -lm -lz $(NET_LIBS),))
$(eval $(call test_schema,test-mpq-compression,$(SHARED_LIB),$(TEST_CFLAGS) -DMPQ_TEST_API -DBZ_TESTS,$(BIN_DIR)/test_mpq_compression$(EXE_EXT),tests/test_runner.c tests/test_mpq_compression.c common/mpq.c,-lshared -lm -lz,))

$(eval $(call test_schema,test-commands,$(SHARED_LIB) $(SHEET_LIB),$(TEST_CFLAGS),$(BIN_DIR)/test_commands$(EXE_EXT),tests/test_runner.c $(WC3_TEST_DIR)/test_commands.c client/cl_screenshot.c common/common.c common/cmd.c common/cvar.c common/msg.c common/net.c common/mpq.c,-lsheet -lshared -lm -lz $(NET_LIBS),,test-assets))
$(eval $(call test_schema,test-sound,$(CLIENT_HEADERS) $(COMMON_HEADERS) sound/s_local.h vendor/minimp3/minimp3.h tests/resources/sound-test.mp3,$(CFLAGS) -DBZ_TESTS -DTRUE=1 -DFALSE=0,$(BIN_DIR)/test_sound$(EXE_EXT),tests/test_runner.c tests/test_sound.c sound/s_sound.c sound/s_mp3.c shared/test.c,$(LIBS) -lm,))
$(eval $(call test_schema,test-music-mp3,client/cl_music.c vendor/minimp3/minimp3.h tests/resources/sound-test.mp3,$(TEST_CFLAGS) -DBZ_TESTS -ffunction-sections -fdata-sections,$(BIN_DIR)/test_music_mp3$(EXE_EXT),tests/test_runner.c tests/test_music_mp3.c sound/s_mp3.c shared/test.c,$(TEST_GC_SECTIONS) $(LIBS) -lm,))
$(eval $(call test_schema,test-server-net,$(SHARED_LIB) $(SHEET_LIB),$(TEST_CFLAGS),$(BIN_DIR)/test_server_net$(EXE_EXT),tests/test_runner.c $(WC3_TEST_DIR)/test_server_net.c $(WC3_TEST_DIR)/test_client_stubs.c client/cl_canvas.c server/sv_init.c server/sv_lan.c server/sv_main.c server/sv_lobby.c server/sv_send.c server/sv_ents.c server/sv_parse.c server/sv_user.c common/net.c common/msg.c,-lsheet -lshared -lm -lz $(NET_LIBS),,test-assets))
$(eval $(call test_schema,test-renderer-model,$(SHARED_LIB) $(SHEET_LIB),$(TEST_CFLAGS) -Wno-unused-function -DBZ_TESTS -DBZ_MDX_RIBBON_HEADLESS -ffunction-sections -fdata-sections,$(BIN_DIR)/test_renderer_model$(EXE_EXT),tests/test_runner.c tests/test_renderer_model.c tests/test_renderer_game.c common/mpq.c renderer/r_model.c renderer/r_trail.c $(WC3_DIR)/renderer/mdx/r_mdx_anim.c $(WC3_DIR)/renderer/mdx/r_mdx_interpolation.c $(WC3_DIR)/renderer/mdx/r_mdx_light.c $(WC3_DIR)/renderer/mdx/r_mdx_particles.c $(WC3_DIR)/renderer/mdx/r_mdx_ribbons.c $(WC3_DIR)/renderer/w3m/r_war3map_special.c,$(TEST_GC_SECTIONS) -lsheet -lshared -lm -lz $(LIBS),,test-assets))
$(eval $(call test_schema,test-mdx-geoset,$(SHARED_LIB) $(WC3_DIR)/renderer/mdx/r_mdx_geoset.c,$(TEST_CFLAGS) -Wno-unused-function -Wno-unused-variable -ffunction-sections -fdata-sections,$(BIN_DIR)/test_mdx_geoset$(EXE_EXT),tests/test_runner.c tests/test_mdx_geoset.c,$(TEST_GC_SECTIONS) -lshared -lm $(LIBS),))
$(eval $(call test_schema,test-mdx-texture,$(RENDERER_LIB) $(SHARED_LIB),$(TEST_CFLAGS),$(BIN_DIR)/test_mdx_texture$(EXE_EXT),tests/test_runner.c tests/test_mdx_texture.c,-lrenderer -lshared -lm $(LIBS),))
$(eval $(call test_schema,test-ui-canvas,$(RENDERER_LIB) $(SHARED_LIB),$(TEST_CFLAGS),$(BIN_DIR)/test_ui_canvas$(EXE_EXT),tests/test_runner.c tests/test_ui_canvas.c,-lrenderer -lshared -lm $(LIBS),))
$(eval $(call test_schema,test-mdx-ui,$(SHARED_LIB) client/tr_public.h $(WC3_DIR)/renderer/mdx/r_mdx.h games/warcraft-3/renderer/mdx/r_mdx_render.c games/warcraft-3/renderer/r_weather.c games/warcraft-3/common/weather.h renderer/r_particles.c,$(TEST_CFLAGS) -Wno-unused-function -Wno-unused-variable,$(BIN_DIR)/test_mdx_ui$(EXE_EXT),tests/test_runner.c tests/test_mdx_ui.c,-lshared -lm $(LIBS),))
$(eval $(call test_schema,test-renderer-view,$(SHARED_LIB) renderer/r_view.c renderer/r_trace.c renderer/r_camera_height.h renderer/r_local.h renderer/r_profile.c renderer/r_profile.h,$(TEST_CFLAGS),$(BIN_DIR)/test_renderer_view$(EXE_EXT),tests/test_runner.c tests/test_renderer_view.c tests/test_renderer_trace.c tests/test_renderer_profile.c renderer/r_trace.c renderer/r_camera_height.c,-lshared -lm $(LIBS),))
$(eval $(call test_schema,test-renderer-frame,$(SHARED_LIB) $(CLIENT_HEADERS) $(COMMON_HEADERS) $(wildcard renderer/*.h) renderer/r_main.c common/main.c,$(TEST_CFLAGS) -Wno-unused-function -Wno-unused-variable -ffunction-sections -fdata-sections,$(BIN_DIR)/test_renderer_frame$(EXE_EXT),tests/test_runner.c tests/test_renderer_frame.c renderer/r_shader.c,$(TEST_GC_SECTIONS) -lshared -lm $(LIBS),))
$(eval $(call test_schema,test-renderer-font,$(SHARED_LIB) renderer/r_font.c renderer/r_local.h renderer/stb/stb_truetype.h,$(TEST_CFLAGS) -Wno-unused-function -Wno-unused-variable -ffunction-sections -fdata-sections,$(BIN_DIR)/test_renderer_font$(EXE_EXT),tests/test_runner.c tests/test_renderer_font.c,$(TEST_GC_SECTIONS) -lshared -lm $(LIBS),))
$(eval $(call test_schema,test-renderer-shadows,$(SHARED_LIB) $(SHEET_LIB),$(TEST_CFLAGS) -Wno-unused-function -DBZ_TESTS -DUSE_SHADOWMAPS -DBZ_MDX_RIBBON_HEADLESS -ffunction-sections -fdata-sections,$(BIN_DIR)/test_renderer_shadows$(EXE_EXT),tests/test_runner.c tests/test_renderer_model.c tests/test_renderer_game.c common/mpq.c renderer/r_model.c renderer/r_trail.c $(WC3_DIR)/renderer/mdx/r_mdx_anim.c $(WC3_DIR)/renderer/mdx/r_mdx_interpolation.c $(WC3_DIR)/renderer/mdx/r_mdx_light.c $(WC3_DIR)/renderer/mdx/r_mdx_particles.c $(WC3_DIR)/renderer/mdx/r_mdx_ribbons.c $(WC3_DIR)/renderer/w3m/r_war3map_special.c,$(TEST_GC_SECTIONS) -lsheet -lshared -lm -lz $(LIBS),,test-assets))
$(eval $(call test_schema,test-galaxy,$(SHARED_LIB) $(JASS_LIB),$(TEST_CFLAGS) -DBZ_TESTS,$(BIN_DIR)/test_galaxy$(EXE_EXT),tests/test_runner.c tests/test_galaxy.c games/starcraft-2/game/galaxy/galaxy_host.c games/starcraft-2/game/galaxy/galaxy_ui_state.c games/starcraft-2/game/galaxy/galaxy_techtree_state.c,-lshared -ljass -lm,))
$(eval $(call test_schema,test-menu,$(SHARED_LIB) $(JASS_LIB) $(SHEET_LIB),$(TEST_MENU_CFLAGS),$(BIN_DIR)/test_openwarcraft3_ui$(EXE_EXT),tests/test_runner.c $(TEST_UI_SRCS) $(WC3_DIR)/common/campaign_progress.c common/mpq.c common/cmd.c common/common.c common/cvar.c common/msg.c common/net.c $(call CSRC,$(WC3_DIR)/menu),-lsheet -lshared -ljass -lm -lz $(NET_LIBS),,test-assets))

test-mpq-compat: mpqtool $(MPQ_TEST)
	@$(MPQ_TEST) -mpq=$(MPQ)

# ---------------------------------------------------------------------------
# test-assets — generate fixture resources and pack them into build/tests/tests.mpq
#
# Generated files (never committed):
#   build/tests/resources/TestUI/Textures/*.blp  — via blpgen
#   build/tests/resources/TestUI/Models/*.mdx    — via mdxgen
# Source-controlled fixtures ($(WC3_TEST_DIR)/resources-src/**/*) are packed directly.
# Recreate deterministically when fixture sources, tools, or recipes change.
# ---------------------------------------------------------------------------
TESTS_DIR     := build/tests
TESTS_MPQ     := $(TESTS_DIR)/tests.mpq
TESTS_RES_DIR := $(TESTS_DIR)/resources
TESTS_SRC_DIR := $(WC3_TEST_DIR)/resources-src

$(eval $(call test_fixture_schema,test-assets,$(TESTS_MPQ),$(TESTS_SRC_DIR),$(addprefix $(BIN_DIR)/,$(addsuffix $(EXE_EXT),blpgen mdxgen mpqtool)),games/warcraft-3/game.mk Makefile tools/wc3terrainfixturegen.py tools/wc3fixturegen.py))

$(TESTS_MPQ): | $(TESTS_DIR)
	@rm -rf $(TESTS_RES_DIR)
	@echo "[test-assets] generating textures"
	@mkdir -p $(TESTS_RES_DIR)/TestUI/Textures
	@for tex in \
		"solid 1 1 ffffffff $(TESTS_RES_DIR)/TestUI/Textures/solid_white.blp" \
		"checker 8 8 2 $(TESTS_RES_DIR)/TestUI/Textures/checker_8x8.blp" \
		"alpha_ring 16 16 $(TESTS_RES_DIR)/TestUI/Textures/alpha_ring_16x16.blp" \
		"panel_border 32 32 2 $(TESTS_RES_DIR)/TestUI/Textures/panel_border_32x32.blp" \
		"paletted 8 8 2 $(TESTS_RES_DIR)/TestUI/Textures/paletted_checker_8x8.blp"; do \
		$(BIN_DIR)/blpgen$(EXE_EXT) $$tex; \
	done
	@mkdir -p $(TESTS_RES_DIR)/MapOverlay/Textures
	@$(BIN_DIR)/blpgen$(EXE_EXT) checker 8 8 2 $(TESTS_RES_DIR)/MapOverlay/Textures/minimap_hero.blp
	@echo "[test-assets] generating models"
	@mkdir -p $(TESTS_RES_DIR)/TestUI/Models $(TESTS_RES_DIR)/Units/Creeps/Medivh $(TESTS_RES_DIR)/Buildings/Other/ElvenFishVillageBuilding0 $(TESTS_RES_DIR)/Buildings/Other/ElvenFishVillageBuildingRuined2
	@for model in \
		"quad_sprite TestUI/Textures/checker_8x8.blp $(TESTS_RES_DIR)/TestUI/Models/quad_sprite.mdx" \
		"panel_sprite TestUI/Textures/solid_white.blp $(TESTS_RES_DIR)/TestUI/Models/panel_sprite.mdx" \
		"ui_panel TestUI/Textures/solid_white.blp $(TESTS_RES_DIR)/TestUI/Models/ui_panel.mdx" \
		"anim_pulse TestUI/Textures/alpha_ring_16x16.blp $(TESTS_RES_DIR)/TestUI/Models/anim_pulse.mdx" \
		"anim_projectile TestUI/Textures/alpha_ring_16x16.blp $(TESTS_RES_DIR)/TestUI/Models/anim_projectile.mdx" \
		"anim_oneshot TestUI/Textures/alpha_ring_16x16.blp $(TESTS_RES_DIR)/TestUI/Models/anim_oneshot.mdx" \
		"doodad_birth TestUI/Textures/solid_white.blp $(TESTS_RES_DIR)/Buildings/Other/ElvenFishVillageBuildingRuined2/ElvenFishVillageBuildingRuined2.mdx" \
		"doodad TestUI/Textures/solid_white.blp $(TESTS_RES_DIR)/Buildings/Other/ElvenFishVillageBuilding0/ElvenFishVillageBuilding0.mdx" \
		"morph TestUI/Textures/solid_white.blp $(TESTS_RES_DIR)/Units/Creeps/Medivh/Medivh.mdx"; do \
		$(BIN_DIR)/mdxgen$(EXE_EXT) $$model; \
	done
	@cp $(TESTS_RES_DIR)/TestUI/Models/anim_pulse.mdx $(TESTS_RES_DIR)/TestUI/Models/flame-strike-warning.mdx
	@cp $(TESTS_RES_DIR)/TestUI/Models/anim_oneshot.mdx $(TESTS_RES_DIR)/TestUI/Models/flame-strike-impact-1.mdx
	@cp $(TESTS_RES_DIR)/TestUI/Models/anim_oneshot.mdx $(TESTS_RES_DIR)/TestUI/Models/flame-strike-impact-2.mdx
	@cp $(TESTS_RES_DIR)/TestUI/Models/anim_oneshot.mdx $(TESTS_RES_DIR)/TestUI/Models/flame-strike-impact-3.mdx
	@cp $(TESTS_RES_DIR)/TestUI/Models/anim_pulse.mdx $(TESTS_RES_DIR)/TestUI/Models/flame-strike-damage.mdx
	@cp $(TESTS_RES_DIR)/TestUI/Models/anim_pulse.mdx $(TESTS_RES_DIR)/TestUI/Models/flame-strike-embers.mdx
	@echo "[test-assets] packing map-overlay fixture MPQ"
	@mkdir -p $(TESTS_RES_DIR)/Maps
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_RES_DIR)/Maps/MapOverlay.w3x pack \
		$(TESTS_SRC_DIR)/MapOverlay/Units/CampaignUnitFunc.txt "Units\\CampaignUnitFunc.txt" \
		$(TESTS_SRC_DIR)/MapOverlay/war3mapMisc.txt war3mapMisc.txt \
		$(TESTS_SRC_DIR)/MapOverlay/war3mapSkin.txt war3mapSkin.txt \
		$(TESTS_SRC_DIR)/MapOverlay/war3map.w3a war3map.w3a \
		$(TESTS_SRC_DIR)/MapOverlay/war3map.w3b war3map.w3b \
		$(TESTS_SRC_DIR)/MapOverlay/Scripts/test_dataset.ai "Scripts\\test_dataset.ai" \
		$(TESTS_SRC_DIR)/MapOverlay/Scripts/test_dataset.ai "Melee_V1\\Scripts\\test_idle.ai" \
		$(TESTS_SRC_DIR)/MapOverlay/Scripts/empty.ai "Melee_V1\\Scripts\\test_placeholder.ai" \
		$(TESTS_RES_DIR)/MapOverlay/Textures/minimap_hero.blp "Textures\\minimap_hero.blp"
	@echo "[test-assets] packing tileset-archive fixture MPQ"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_RES_DIR)/O.mpq pack \
		$(TESTS_RES_DIR)/TestUI/Textures/checker_8x8.blp "ReplaceableTextures\\Cliff\\Cliff1.blp"
	@python3 tools/wc3terrainfixturegen.py $(TESTS_RES_DIR)/RampTerrain
	@mkdir -p $(TESTS_RES_DIR)/Maps/Campaign $(TESTS_RES_DIR)/Maps/FrozenThrone/Campaign
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_RES_DIR)/Maps/Campaign/Human03.w3m pack \
		$(TESTS_RES_DIR)/RampTerrain/Human03/war3map.w3e war3map.w3e
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_RES_DIR)/Maps/FrozenThrone/Campaign/NightElfX04.w3x pack \
		$(TESTS_RES_DIR)/RampTerrain/NightElfX04/war3map.w3e war3map.w3e
	@echo "[test-assets] packing tests.mpq"
	@python3 tools/wc3fixturegen.py $(TESTS_RES_DIR)/TransportMap
	@set --; for f in $(TESTS_RES_DIR)/TransportMap/*; do \
		set -- "$$@" "$$f" "$${f##*/}"; done; \
	$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_RES_DIR)/Maps/Transport.w3m pack "$$@"
	@for kind in lobby direct; do \
		python3 tools/wc3fixturegen.py $(TESTS_RES_DIR)/LaunchMap-$$kind $$kind || exit 1; \
		set --; for f in $(TESTS_RES_DIR)/LaunchMap-$$kind/*; do \
			set -- "$$@" "$$f" "$${f##*/}"; done; \
		$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_RES_DIR)/Maps/Launch-$$kind.w3m pack "$$@" || exit 1; \
	done
	@set --; \
	for f in $$(find $(TESTS_RES_DIR) -type f | sort); do \
		rel=$${f#$(TESTS_RES_DIR)/}; case "$$rel" in TransportMap/*|RampTerrain/*|LaunchMap-*/*) continue;; esac; set -- "$$@" "$$f" "$$rel"; \
	done; \
	for f in $$(find $(TESTS_SRC_DIR) -type f | sort); do \
		rel=$${f#$(TESTS_SRC_DIR)/}; arc=$$rel; \
		case "$$rel" in TestUI/FrameDef/*|TestUI/CampaignStrings*) arc=UI/$${rel#TestUI/};; \
		MapOverlay/*) continue;; esac; \
		set -- "$$@" "$$f" "$$arc"; \
	done; \
	$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_MPQ) pack "$$@"

test-assets:
	@echo "[test-assets] verifying archive"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_MPQ) ls | grep -q "TestUI/" && echo "  ls OK"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_MPQ) cat Maps/Campaign/Human02.w3m | grep -q "Human02" && echo "  cat map OK"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_MPQ) cat TestUI/Frames/basic_layout.fdf | grep -q "TestRootFrame" && echo "  cat FDF OK"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_MPQ) cat TestUI/Textures/solid_white.blp | head -c4 | grep -q "BLP2" && echo "  cat BLP OK"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_MPQ) cat Units/ItemData.slk | \
		grep -q "Test Attack Item" && echo "  cat item SLK OK"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_MPQ) cat Units/AbilityData.slk | \
		grep -q "AInv" && echo "  cat ability SLK OK"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_MPQ) cat Splats/SpawnData.slk | \
		grep -q "TestSpawn" && echo "  cat spawn data OK"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_MPQ) cat Units/AbilityBuffData.slk | \
		grep -q "Biml" && echo "  cat ability buff SLK OK"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_MPQ) cat Units/UpgradeData.slk | \
		grep -q "Rhme" && echo "  cat upgrade SLK OK"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_MPQ) cat Units/ItemFunc.txt | \
		grep -q "spro" && echo "  cat item UI OK"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_MPQ) cat UI/war3skins.txt | \
		grep -q "ConsoleInventoryCoverTexture" && echo "  cat skin UI OK"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_MPQ) cat UI/SoundInfo/UISounds.slk | \
		grep -q "InterfaceError" && echo "  cat UI sound SLK OK"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_MPQ) cat UI/SoundInfo/AbilitySounds.slk | \
		grep -q "TestAbilitySound" && echo "  cat ability sound SLK OK"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_MPQ) cat UI/SoundInfo/Music.slk | \
		grep -q "TestMusic" && echo "  cat music SLK OK"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_MPQ) cat Units/UnitBalance.slk | grep -q "hpea" && echo "  cat unit SLK OK"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(TESTS_MPQ) cat Scripts/common.j | \
		grep -q "playergameresult" && echo "  cat common.j OK"
	@echo "[test-assets] done — $(TESTS_MPQ)"

$(TESTS_DIR):
	@mkdir -p $@

download: $(ZIP_FILE)
	mkdir -p $(DATA_DIR)
	unzip -o $(ZIP_FILE) -d $(DATA_DIR)

$(ZIP_FILE):
	curl -L -o $(ZIP_FILE) $(ZIP_URL)

WC3_PHONY := wc3-build jass-tool jass sheet renderer game menu openwarcraft3 run run-demo run-map dump-wc3-jass wc3-sc2api-proto \
	audit-wc3-maps test-wc3-map-audit audit-wc3-hero-saveload test-wc3-hero-saveload-audit test-jass-rawcodes test \
	test-gl-shader test-commands test-server-net test-renderer-model test-mdx-geoset test-mdx-ui test-mdx-texture test-renderer-view test-renderer-frame test-renderer-font test-renderer-shadows test-galaxy test-menu test-mpq-compat test-assets test-render-golden \
	update-render-golden openwarcraft3-tests test-wc3-engine download

.PHONY: test-menu-boundary test-game-import-boundary test-game-abi-boundary
test-game-import-boundary: test-game-abi-boundary

test-game-abi-boundary:
	@python3 tools/game_abi_audit.py

test-menu-boundary:
	@python3 tools/menu_boundary_audit.py

.PHONY: test-wc3-iso-import
test-wc3-iso-import: $(BIN_DIR)/isoextract$(EXE_EXT) $(BIN_DIR)/wc3setup$(EXE_EXT)
	@python3 tools/test_wc3setup_import.py $(BIN_DIR)/isoextract$(EXE_EXT) $(BIN_DIR)/wc3setup$(EXE_EXT)

.PHONY: test-browser
test-browser:
	node --test port/web/tests/*.test.cjs

# These tests include the terrain bakers directly; keep incremental regression runs current.
$(BIN_DIR)/test_renderer_model$(EXE_EXT) $(BIN_DIR)/test_renderer_shadows$(EXE_EXT): $(wildcard $(WC3_DIR)/renderer/w3m/*.[ch]) renderer/r_cliff.h
$(RENDERER_LIB): $(wildcard $(WC3_DIR)/renderer/w3m/*.h) renderer/r_cliff.h

$(RENDERER_LIB): $(WC3_DIR)/common/wc3_coords.h renderer/r_game.h

.PHONY: test-render-harness test-mpq-compression

$(BIN_DIR)/test_renderer_model$(EXE_EXT) $(BIN_DIR)/test_renderer_shadows$(EXE_EXT): $(wildcard vendor/gl_shader/*.[ch])

$(eval $(call test_schema,test-gl-shader,$(wildcard vendor/gl_shader/*.[ch]),$(TEST_CFLAGS),$(BIN_DIR)/test_gl_shader$(EXE_EXT),tests/test_runner.c tests/test_gl_shader.c shared/test.c,$(LIBS),))

# Prepare a local, generated copy of Blizzard's s2client-proto definitions and
# append OpenRealm's Warcraft III Race values. This target never downloads
# dependencies; SC2API_PROTO_DIR must name a local checkout/source export.
.PHONY: wc3-sc2api-proto
wc3-sc2api-proto:
	@if [ "$(PROTOBUF)" != "1" ]; then \
		echo "wc3-sc2api-proto requires PROTOBUF=1" >&2; exit 1; \
	fi
	@if [ -z "$(SC2API_PROTO_DIR)" ]; then \
		echo "set SC2API_PROTO_DIR to a local Blizzard s2client-proto checkout/export" >&2; exit 1; \
	fi
	@if ! command -v "$(PROTOC_C)" >/dev/null 2>&1; then \
		echo "wc3-sc2api-proto requires $(PROTOC_C)" >&2; exit 1; \
	fi
	@python3 tools/prepare_sc2api_proto.py --source "$(SC2API_PROTO_DIR)" --output "$(SC2API_PROTO_GEN_DIR)"
	@rm -rf "$(SC2API_C_GEN_DIR)"
	@mkdir -p "$(SC2API_C_GEN_DIR)"
	@"$(PROTOC_C)" --proto_path="$(SC2API_PROTO_GEN_DIR)" --c_out="$(SC2API_C_GEN_DIR)" \
		"$(SC2API_PROTO_GEN_DIR)"/s2clientprotocol/*.proto
	@echo "[wc3-sc2api-proto]"

.PHONY: test-sc2api-transport
ifeq ($(SC2API),1)
test-sc2api-transport: $(WC3_TEST_BINARY) test-assets
	@python3 tests/test_sc2api_transport.py --binary "$(WC3_TEST_BINARY)" --data "$(TESTS_DIR)"
else
test-sc2api-transport:
	@echo "test-sc2api-transport requires SC2API=1" >&2; exit 1
endif

# Driver-level shadow filtering regression; requires a GL display (hidden window).
.PHONY: test-renderer-shadow-pixels
$(eval $(call test_schema,test-renderer-shadow-pixels,$(RENDERER_LIB) $(SHARED_LIB),$(TEST_CFLAGS),$(BIN_DIR)/test_renderer_shadow_pixels$(EXE_EXT),tests/test_runner.c tests/test_renderer_shadow_pixels.c,-lrenderer -lshared -lm $(LIBS),))

.PHONY: test-test-build
test-test-build:
	@python3 tests/test_test_build.py
