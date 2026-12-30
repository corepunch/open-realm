SC2_DIR      := games/starcraft-2
SC2_TEST_DIR := $(SC2_DIR)/tests

RENDERER_SC2_LIB := $(LIB_DIR)/librenderer-sc2$(LIB_EXT)
GAME_SC2_LIB     := $(LIB_DIR)/libgame-sc2$(LIB_EXT)
MENU_SC2_LIB       := $(LIB_DIR)/libmenu-sc2$(LIB_EXT)
SC2_BINARY       := $(BIN_DIR)/opensc2$(EXE_EXT)
SC2_CASC_BINARY  := $(BIN_DIR)/opensc2-casc$(EXE_EXT)
CASCLIB_SRC      ?= build/sc2-retail-casc-audit-tool/CascLib
CASCLIB_BUILD    ?= build/sc2-retail-casc-audit-tool/CascLib-build
SC2_CASC_CONFIG  := $(SC2_DIR)/storage/sc2_casc_mounts.h
SC2_CASC_CFLAGS  := -DHAVE_CASC -I$(CASCLIB_SRC)/src -DCASCLIB_NO_AUTO_LINK_LIBRARY -DCASCLIB_NODEBUG -include $(SC2_CASC_CONFIG)
SC2_CASC_LIBS    := $(CASCLIB_BUILD)/libcasc.a $(if $(filter Darwin,$(shell uname -s)),-lc++,-lstdc++)
SC2_CASC_BACKEND := $(BIN_DIR)/sc2-casc-backend.o
SC2_GAME_HEADERS := $(shell find $(SC2_DIR)/game -name '*.h' | sort)
SC2_COMMON_SRCS  := $(shell find $(SC2_DIR)/common -name '*.c' 2>/dev/null | sort)
SC2_COMMON_HEADERS := $(wildcard $(SC2_DIR)/common/*.h)

SC2_DEBUG_CFLAGS ?=
SC2_CFLAGS       := $(CFLAGS) $(SC2_DEBUG_CFLAGS) -I$(SC2_DIR) -DSC2 -DOW3_LOAD_ALL_MPQS -Wno-unused-function -DBZ_GAME=\"starcraft-2\" -DUSE_SHADOWMAPS
SC2_IMPL_CFLAGS  := $(SC2_CFLAGS) -DSTB_SC2LAYOUT_IMPLEMENTATION -DSTB_SC2LAYOUT_GLOBALS
SC2_TEST_CFLAGS  := $(SC2_CFLAGS) -I. -Itests -Icommon -Ishared -DTEST_SC2_MPQ=\"$(TESTS_DIR)/test-sc2.SC2Maps\"

renderer-sc2: $(RENDERER_SC2_LIB)
game-sc2:     $(GAME_SC2_LIB)
menu-sc2:       $(MENU_SC2_LIB)
opensc2:      $(SC2_BINARY)
opensc2-casc: $(SC2_CASC_BINARY)

$(CASCLIB_SRC)/src/CascLib.h $(CASCLIB_BUILD)/libcasc.a:
	@echo "Missing $@. Build CascLib as documented in docs/games/starcraft-2/map-storage-and-loading.md and set CASCLIB_SRC and CASCLIB_BUILD." >&2
	@exit 1

# The front end loads its UI directly from the supplied SC2 archives.
SC2_DATA ?= $(if $(SC2DATA),$(SC2DATA),data/StarCraft2)
run-sc2: $(SC2_BINARY) install-share
	@tools/run_sc2_iso.sh "$(SC2_BINARY)" "$(SC2_DATA)" $(ARGS)

build-run-sc2: run-sc2

run-sc2-terran: $(SC2_BINARY) install-share
	$(SC2_BINARY) -data data/StarCraft2 +map Maps/TerranTest.SC2Components $(ARGS)

run-sc2-protoss: $(SC2_BINARY) install-share
	$(SC2_BINARY) -data data/StarCraft2 +map Maps/ProtossTest.SC2Components $(ARGS)

run-sc2-zerg: $(SC2_BINARY) install-share
	$(SC2_BINARY) -data data/StarCraft2 +map Maps/ZergTest.SC2Components $(ARGS)

$(BIN_DIR)/m3tool$(EXE_EXT): tools/m3tool.c $(TOOL_DEPS) $(CLIENT_HEADERS) $(COMMON_HEADERS) | $(BIN_DIR) $(SHARED_LIB) $(SHEET_LIB) $(RENDERER_SC2_LIB)
	@$(CC) $(SC2_CFLAGS) -o $@ $< \
		$(RPATH) $(LDFLAGS) -lrenderer-sc2 -lsheet -lshared $(LIBS) -lm -lz

$(BIN_DIR)/sc2map$(EXE_EXT): tools/sc2map.c $(SC2_DIR)/common/sc2_map.c $(SC2_DIR)/common/sc2_map.h common/mpq.c | $(BIN_DIR) $(SHARED_LIB)
	@$(CC) $(SC2_CFLAGS) -o $@ tools/sc2map.c $(SC2_DIR)/common/sc2_map.c common/mpq.c \
		$(RPATH) $(LDFLAGS) -lshared -lm -lz

$(eval $(call unity_lib_schema,$(RENDERER_SC2_LIB),$(RENDERER_BASE_DEPS) $(call CSRC,renderer $(SC2_DIR)/renderer) $(SC2_COMMON_SRCS),renderer-sc2,renderer $(SC2_DIR)/renderer,,$(SC2_CFLAGS) -DUSE_MODEL_LAYER_EFFECTS,common/mpq.c,$(RENDERER_SHARED_LIBS)))

$(eval $(call unity_lib_schema,$(GAME_SC2_LIB),$(SC2_GAME_HEADERS) $(GAME_BASE_DEPS) $(JASS_LIB) $(WORLD_CORE_SRCS) $(SC2_COMMON_SRCS) $(call CSRC,$(SC2_DIR)/game),game-sc2,$(SC2_DIR)/game,,$(SC2_IMPL_CFLAGS),common/mpq.c,-ljass -lshared $(LIBS) -lm -lz))

$(eval $(call unity_lib_schema,$(MENU_SC2_LIB),$(UI_BASE_DEPS) client/menu.h $(call CSRC,$(SC2_DIR)/menu) $(wildcard $(SC2_DIR)/menu/*.h),menu-sc2,$(SC2_DIR)/menu,,$(SC2_IMPL_CFLAGS),,-lshared -lm))

SC2_APP_DEPS := $(SHARED_LIB) $(SHEET_LIB) $(GAME_SC2_LIB) $(RENDERER_SC2_LIB) $(MENU_SC2_LIB) $(APP_SRCS) $(CLIENT_HEADERS)
SC2_APP_LIBS := -lsheet -lshared -lgame-sc2 -lrenderer-sc2 -lmenu-sc2 $(LIBS) -lz
$(eval $(call app_schema,$(SC2_BINARY),$(SC2_APP_DEPS),opensc2,$(SC2_IMPL_CFLAGS),$(SC2_APP_LIBS)))
$(SC2_CASC_BACKEND): common/casc.c common/mpq.h $(SC2_CASC_CONFIG) $(CASCLIB_SRC)/src/CascLib.h | $(BIN_DIR)
	@echo "[sc2-casc-backend]"
	@$(CXX) $(CFLAGS) $(SC2_CASC_CFLAGS) -std=c++17 -x c++ -c common/casc.c -o $@

$(eval $(call app_schema,$(SC2_CASC_BINARY),$(SC2_APP_DEPS) $(CASCLIB_BUILD)/libcasc.a $(SC2_CASC_BACKEND),opensc2-casc,$(SC2_IMPL_CFLAGS) $(SC2_CASC_CFLAGS) -DCASC_SEPARATE_BACKEND,$(SC2_APP_LIBS) -x none $(SC2_CASC_BACKEND) $(SC2_CASC_LIBS)))

# ---------------------------------------------------------------------------
# Standalone test binaries
# ---------------------------------------------------------------------------
# Inline camera adapters compile into each consumer; header edits previously left the live game stale.
$(SC2_BINARY) $(GAME_SC2_LIB) $(RENDERER_SC2_LIB) $(MENU_SC2_LIB) $(BIN_DIR)/test_sc2$(EXE_EXT): $(SC2_COMMON_HEADERS)
$(SC2_BINARY) $(SC2_CASC_BINARY): $(SC2_DIR)/game.mk $(SC2_COMMON_HEADERS)
$(RENDERER_SC2_LIB) $(BIN_DIR)/test_sc2$(EXE_EXT): $(SC2_DIR)/renderer/m3/r_m3.h

SC2_TEST_RES_DIR := $(TESTS_DIR)/sc2-resources
SC2_TEST_SRC_DIR := $(SC2_TEST_DIR)/resources-src
SC2_TEST_MAP_DIRS := $(SC2_DIR)/share/Maps/TerranTest.SC2Components $(SC2_DIR)/share/Maps/ProtossTest.SC2Components $(SC2_DIR)/share/Maps/ZergTest.SC2Components
SC2_TEST_MPQ     := $(TESTS_DIR)/test-sc2.SC2Maps

SC2_MENU_SRCS := $(call CSRC,$(SC2_DIR)/menu)
$(BIN_DIR)/test_sc2$(EXE_EXT): $(wildcard $(SC2_DIR)/menu/*.h)
SC2_MENU_TESTS := $(SC2_TEST_DIR)/test_sc2_menu.c $(SC2_TEST_DIR)/test_sc2_menu_maps.c $(SC2_TEST_DIR)/test_sc2_catalog.c $(SC2_TEST_DIR)/test_sc2_style.c $(SC2_TEST_DIR)/test_sc2_background.c $(SC2_TEST_DIR)/test_sc2_retail_menu.c
$(eval $(call test_schema,test-sc2,$(SHARED_LIB) $(SHEET_LIB),$(SC2_TEST_CFLAGS),$(BIN_DIR)/test_sc2$(EXE_EXT),tests/test_runner.c $(SC2_TEST_DIR)/test_sc2_map.c $(SC2_TEST_DIR)/test_sc2_layout.c $(SC2_TEST_DIR)/test_sc2_consoleui.c $(SC2_MENU_TESTS) $(SC2_MENU_SRCS) $(SC2_TEST_DIR)/stb_sc2layout_impl.c $(SC2_DIR)/common/sc2_map.c common/common.c common/cmd.c common/cvar.c common/msg.c common/net.c common/mpq.c,-lsheet -lshared -lm -lz $(NET_LIBS),,test-sc2-assets))

$(eval $(call test_fixture_schema,test-sc2-assets,$(SC2_TEST_MPQ),$(SC2_TEST_SRC_DIR) $(SC2_TEST_MAP_DIRS),$(addprefix $(BIN_DIR)/,$(addsuffix $(EXE_EXT),sc2fixturegen mpqtool)),games/starcraft-2/game.mk Makefile))

$(SC2_TEST_MPQ): | $(TESTS_DIR)
	@rm -rf $(SC2_TEST_RES_DIR)
	@echo "[test-sc2-assets] generating SC2 terrain fixtures"
	@mkdir -p $(SC2_TEST_RES_DIR)/Maps/Test/Tiny.SC2Map
	@$(BIN_DIR)/sc2fixturegen$(EXE_EXT) map-info $(SC2_TEST_RES_DIR)/Maps/Test/Tiny.SC2Map/MapInfo
	@$(BIN_DIR)/sc2fixturegen$(EXE_EXT) height-map $(SC2_TEST_RES_DIR)/Maps/Test/Tiny.SC2Map/t3HeightMap
	@$(BIN_DIR)/sc2fixturegen$(EXE_EXT) sync-height-map $(SC2_TEST_RES_DIR)/Maps/Test/Tiny.SC2Map/t3SyncHeightMap
	@$(BIN_DIR)/sc2fixturegen$(EXE_EXT) cell-flags $(SC2_TEST_RES_DIR)/Maps/Test/Tiny.SC2Map/t3CellFlags
	@$(BIN_DIR)/sc2fixturegen$(EXE_EXT) cliff-levels $(SC2_TEST_RES_DIR)/Maps/Test/Tiny.SC2Map/t3SyncCliffLevel
	@$(BIN_DIR)/sc2fixturegen$(EXE_EXT) texture-masks $(SC2_TEST_RES_DIR)/Maps/Test/Tiny.SC2Map/t3TextureMasks
	@$(BIN_DIR)/sc2fixturegen$(EXE_EXT) hard-tiles $(SC2_TEST_RES_DIR)/Maps/Test/Tiny.SC2Map/t3HardTile
	@echo "[test-sc2-assets] packing test-sc2.SC2Maps"
	@set --; \
	for f in $$(find $(SC2_TEST_RES_DIR) -type f | sort); do \
		rel=$${f#$(SC2_TEST_RES_DIR)/}; set -- "$$@" "$$f" "$$rel"; \
	done; \
	for f in $$(find $(SC2_TEST_SRC_DIR) -type f | sort); do \
		rel=$${f#$(SC2_TEST_SRC_DIR)/}; \
		if [ -f "$(SC2_TEST_RES_DIR)/$$rel" ]; then continue; fi; \
		set -- "$$@" "$$f" "$$rel"; \
	done; \
	for f in $$(find $(SC2_TEST_MAP_DIRS) -type f | sort); do \
		rel=$${f#$(SC2_DIR)/share/}; \
		set -- "$$@" "$$f" "$$rel"; \
	done; \
	$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(SC2_TEST_MPQ) pack "$$@"

test-sc2-assets: $(BIN_DIR)/sc2map$(EXE_EXT)
	@echo "[test-sc2-assets] verifying archive"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(SC2_TEST_MPQ) ls Maps/Test/Tiny.SC2Map | grep -q "MapInfo" && echo "  ls map OK"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(SC2_TEST_MPQ) cat Maps/Test/Tiny.SC2Map/Objects | grep -q "UnitType=\"Marine\"" && echo "  cat objects OK"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(SC2_TEST_MPQ) cat Maps/ProtossTest.SC2Components/Objects | grep -q 'UnitType="Zealot"' && echo "  protoss roster OK"
	@$(BIN_DIR)/mpqtool$(EXE_EXT) -mpq $(SC2_TEST_MPQ) info Maps/Test/Tiny.SC2Map/t3CellFlags | grep -q "size=80" && echo "  binary cell flags OK"
	@diag="$$( $(BIN_DIR)/sc2map$(EXE_EXT) -mpq $(SC2_TEST_MPQ) Maps/Test/Tiny.SC2Map )"; \
	echo "$$diag" | grep -q "Objects: units=3 doodads=2 points=1 cameras=1 total=7" && \
	echo "$$diag" | grep -q "MarineManifestModel" && \
	echo "$$diag" | grep -q "footprint=Footprint2x2 size=2.000x2.000 fpRadius=1.414" && \
	echo "  sc2map diag OK"

SC2_PHONY := renderer-sc2 game-sc2 menu-sc2 opensc2 opensc2-casc run-sc2 build-run-sc2 \
	run-sc2-terran run-sc2-protoss run-sc2-zerg \
	test-sc2 test-sc2-assets

# Exercise authoritative selection/orders in the same module as the live game.
GAME_SC2_TEST_LIB := $(LIB_DIR)/libgame-sc2-test$(LIB_EXT)
SC2_TEST_BINARY := $(BIN_DIR)/opensc2-tests$(EXE_EXT)
$(eval $(call unity_lib_schema,$(GAME_SC2_TEST_LIB),$(SC2_GAME_HEADERS) $(GAME_BASE_DEPS) $(JASS_LIB) $(WORLD_CORE_SRCS) $(SC2_COMMON_SRCS) $(call CSRC,$(SC2_DIR)/game),game-sc2-test,$(SC2_DIR)/game,,$(SC2_IMPL_CFLAGS) -DBZ_TESTS,common/mpq.c,-ljass -lshared -lrenderer-sc2 $(LIBS) -lm -lz))
$(eval $(call app_schema,$(SC2_TEST_BINARY),$(SHARED_LIB) $(SHEET_LIB) $(GAME_SC2_TEST_LIB) $(RENDERER_SC2_LIB) $(MENU_SC2_LIB) $(APP_SRCS) $(CLIENT_HEADERS) $(SC2_TEST_DIR)/test_sc2_picking.c,opensc2-tests,$(SC2_IMPL_CFLAGS) -DBZ_TESTS,-lsheet -lshared -lgame-sc2-test -lrenderer-sc2 -lmenu-sc2 $(LIBS) -lz,$(SC2_TEST_DIR)/test_sc2_picking.c))
.PHONY: test-sc2-engine
test-sc2-engine: $(SC2_TEST_BINARY) test-sc2-assets | $(TEST_JUNIT_DIR)
	$(if $(CI),TEST_SLOW_MS="$${TEST_SLOW_MS:-0}") TEST_JUNIT="$(TEST_JUNIT_DIR)/test-sc2-engine.xml" TEST_JUNIT_SUITE="test-sc2-engine" $(SC2_TEST_BINARY) -data $(TESTS_DIR) +dedicated 1 +test 'sc2_control.*'
	$(SC2_TEST_BINARY) -data $(TESTS_DIR) +dedicated 1 +test 'sc2_economy.*'
	$(SC2_TEST_BINARY) -data $(TESTS_DIR) +dedicated 1 +test 'sc2_production.*'
	$(SC2_TEST_BINARY) -data $(TESTS_DIR) +dedicated 1 +test 'sc2_harvest.*'
.PHONY: test-sc2-launcher
test-sc2-launcher:
	@python3 tests/test_sc2_launcher.py

test-sc2: test-sc2-launcher test-sc2-engine test-sc2-parity test-sc2-galaxy-audit test-sc2-unit-catalog-audit test-sc2-tech-tree-parser

SC2_PRODUCTION_REPORT_DIR ?= build/reports/sc2-retail-98310/production
.PHONY: test-sc2-retail-production-actions
test-sc2-retail-production-actions: $(SC2_TEST_BINARY) install-share
	@test -d "$(SC2_ROSTER_DATA)/Mods/Core.SC2Mod" || { echo "SC2_ROSTER_DATA is not a StarCraft II data root: $(SC2_ROSTER_DATA)" >&2; exit 2; }
	@mkdir -p "$(SC2_PRODUCTION_REPORT_DIR)"
	@status=0; \
	SC2_ECONOMY_ACTION_MATRIX_PATH="$(abspath $(SC2_PRODUCTION_REPORT_DIR)/actions.tsv)" \
	  $(SC2_TEST_BINARY) -data "$(SC2_ROSTER_DATA)" +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test 'sc2_retail_economy.*' || status=1; \
	SC2_TECH_TREE_CHAIN_CSV_PATH="$(abspath $(SC2_PRODUCTION_REPORT_DIR)/unlock-sequences.csv)" \
	  $(SC2_TEST_BINARY) -data "$(SC2_ROSTER_DATA)" +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test 'sc2_tech_tree_retail.unlock_sequences' || status=1; \
	$(SC2_TEST_BINARY) -data "$(SC2_ROSTER_DATA)" +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test 'sc2_retail_hud.*' || status=1; \
	SC2_TECH_TREE_NATIVE_CSV_PATH="$(abspath $(SC2_PRODUCTION_REPORT_DIR)/techtree-native.csv)" \
	  $(SC2_TEST_BINARY) -data "$(SC2_ROSTER_DATA)" +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test 'sc2_tech_tree_retail.techtree_native_probe' || status=1; \
	$(SC2_TEST_BINARY) -data "$(SC2_ROSTER_DATA)" +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test 'sc2_harvest.*' || status=1; \
	exit $$status

# Optional real-data roster and UnitCreate verification; set SC2_ROSTER_DATA to a local SC2 data root.
SC2_ROSTER_DATA ?= data/StarCraft2
.PHONY: test-sc2-roster test-sc2-roster-models test-sc2-retail-unit-audit
test-sc2-roster: $(SC2_TEST_BINARY) install-share
	@test -d "$(SC2_ROSTER_DATA)/Mods/Core.SC2Mod" || { echo "SC2_ROSTER_DATA is not a StarCraft II data root: $(SC2_ROSTER_DATA)" >&2; exit 2; }
	@status=0; for map in Terran Protoss Zerg; do \
	  $(SC2_TEST_BINARY) -data "$(SC2_ROSTER_DATA)" +dedicated 1 +map "Maps/$${map}Test.SC2Components" +com_frame_limit 1 +test 'sc2_roster.*' || status=1; \
	done; exit $$status
test-sc2-roster-models: $(SC2_TEST_BINARY) install-share
	@test -d "$(SC2_ROSTER_DATA)/Mods/Core.SC2Mod" || { echo "SC2_ROSTER_DATA is not a StarCraft II data root: $(SC2_ROSTER_DATA)" >&2; exit 2; }
	$(SC2_TEST_BINARY) -data "$(SC2_ROSTER_DATA)" +dedicated 1 +com_frame_limit 1 +test 'sc2_roster_models.*'

SC2_RETAIL_ROSTER_JSON := $(TESTS_DIR)/sc2-retail-roster-audit.json
SC2_RETAIL_ROSTER_MANIFEST := $(TESTS_DIR)/sc2-retail-roster-runtime.txt
SC2_RETAIL_MODEL_PATH_MANIFEST := $(TESTS_DIR)/sc2-retail-model-paths.txt
.PHONY: sc2-retail-roster-manifest
sc2-retail-roster-manifest: $(BIN_DIR)/mpqtool$(EXE_EXT)
	@test -d "$(SC2_ROSTER_DATA)/Mods/Core.SC2Mod" || { echo "SC2_ROSTER_DATA is not a StarCraft II data root: $(SC2_ROSTER_DATA)" >&2; exit 2; }
	@mkdir -p "$(TESTS_DIR)"
	python3 tools/sc2_unit_catalog_audit.py -data "$(SC2_ROSTER_DATA)" --mpqtool "$(BIN_DIR)/mpqtool$(EXE_EXT)" > "$(SC2_RETAIL_ROSTER_JSON)"
	python3 tools/sc2_retail_roster_manifest.py "$(SC2_RETAIL_ROSTER_JSON)" "$(SC2_RETAIL_ROSTER_MANIFEST)"

test-sc2-retail-unit-audit: $(SC2_TEST_BINARY) sc2-retail-roster-manifest install-share
	SC2_RETAIL_ROSTER_MANIFEST="$(abspath $(SC2_RETAIL_ROSTER_MANIFEST))" SC2_RETAIL_MODEL_PATH_MANIFEST="$(abspath $(SC2_RETAIL_MODEL_PATH_MANIFEST))" $(SC2_TEST_BINARY) -data "$(SC2_ROSTER_DATA)" +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test 'sc2_roster_audit.*'

SC2_COMBAT_REPORT_DIR ?= build/reports/sc2-retail-98310/combat-acceptance
SC2_RETAIL_BASELINE_WEAPONS ?= games/starcraft-2/game/tests/fixtures/sc2-retail-98310-weapon-baseline.tsv
SC2_RETAIL_CATALOG_PROFILE ?= liberty
.PHONY: test-sc2-retail-report-check
test-sc2-retail-report-check:
	@python3 -B tools/test_sc2_retail_combat_report_check.py
.PHONY: test-sc2-retail-weapons
test-sc2-retail-weapons: $(SC2_TEST_BINARY) $(BIN_DIR)/mpqtool$(EXE_EXT) sc2-retail-roster-manifest install-share test-sc2-retail-report-check
	@test "$(SC2_RETAIL_CATALOG_PROFILE)" = liberty || { echo "this roster target covers the Liberty 5-layer profile; use SC2_RETAIL_CATALOG_PROFILE=liberty" >&2; exit 2; }
	@mkdir -p "$(SC2_COMBAT_REPORT_DIR)"
	@set -e; \
	catalog_tmp=$$(mktemp -d "$(abspath $(SC2_COMBAT_REPORT_DIR))/catalog.XXXXXX"); \
	catalog_dir="$$catalog_tmp/output"; \
	trap 'rm -r "$$catalog_tmp"' EXIT HUP INT TERM; \
	python3 -B tools/sc2_tech_tree_audit.py -data "$(SC2_ROSTER_DATA)" --mpqtool "$(BIN_DIR)/mpqtool$(EXE_EXT)" --liberty-only --out-dir "$$catalog_dir"; \
	SC2_RETAIL_CATALOG_PROFILE="$(SC2_RETAIL_CATALOG_PROFILE)" SC2_RETAIL_REQUIRE_FULL_INVENTORY=1 SC2_RETAIL_ROSTER_MANIFEST="$(abspath $(SC2_RETAIL_ROSTER_MANIFEST))" SC2_RETAIL_BUILDING_MANIFEST="$$catalog_dir/liberty-engine-building-roster.txt" SC2_RETAIL_WEAPON_REPORT_PATH="$(abspath $(SC2_COMBAT_REPORT_DIR)/weapons.tsv)" SC2_RETAIL_WEAPON_SUMMARY_PATH="$(abspath $(SC2_COMBAT_REPORT_DIR)/summary.tsv)" SC2_RETAIL_GATE_REPORT_PATH="$(abspath $(SC2_COMBAT_REPORT_DIR)/gate-activation.tsv)" SC2_RETAIL_ACCEPTANCE_EXPECTED_PATH="$(abspath games/starcraft-2/game/tests/fixtures/sc2-retail-739-acceptance.tsv)" SC2_RETAIL_ACCEPTANCE_REPORT_PATH="$(abspath $(SC2_COMBAT_REPORT_DIR)/liberty-acceptance.tsv)" $(SC2_TEST_BINARY) -data "$(SC2_ROSTER_DATA)" +set sc2_catalog_profile "$(SC2_RETAIL_CATALOG_PROFILE)" +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test 'sc2_retail_weapons.*'
	@python3 -B tools/sc2_retail_combat_report_check.py "$(SC2_RETAIL_BASELINE_WEAPONS)" "$(SC2_COMBAT_REPORT_DIR)/weapons.tsv"

.PHONY: test-sc2-retail-magazines
test-sc2-retail-magazines: $(SC2_TEST_BINARY) install-share
	@test "$(SC2_RETAIL_CATALOG_PROFILE)" = liberty || { echo "this magazine probe covers Liberty; use SC2_RETAIL_CATALOG_PROFILE=liberty" >&2; exit 2; }
	@mkdir -p "$(SC2_COMBAT_739_DIR)"
	@SC2_RETAIL_CATALOG_PROFILE="$(SC2_RETAIL_CATALOG_PROFILE)" SC2_RETAIL_ACCEPTANCE_EXPECTED_PATH="$(abspath games/starcraft-2/game/tests/fixtures/sc2-retail-739-acceptance.tsv)" SC2_RETAIL_ACCEPTANCE_REPORT_PATH="$(abspath $(SC2_COMBAT_739_DIR)/magazine-acceptance.tsv)" $(SC2_TEST_BINARY) -data "$(SC2_ROSTER_DATA)" +set sc2_catalog_profile "$(SC2_RETAIL_CATALOG_PROFILE)" +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test 'sc2_retail_magazines.*'

SC2_COMBAT_739_DIR ?= build/reports/sc2-retail-98310/combat-739
SC2_COMBAT_739_PROFILE_DATA ?= $(SC2_ROSTER_DATA)
SC2_COMBAT_739_CLIF ?= $(SC2_COMBAT_739_DIR)/terrain/zchar01.t3SyncCliffLevel
SC2_COMBAT_739_PROVENANCE ?= $(SC2_COMBAT_739_DIR)/infested-terran-provenance-final.json
SC2_COMBAT_739_PROVENANCE_XML ?=
SC2_COMBAT_739_PROVENANCE_SCRIPTS ?=
SC2_COMBAT_739_PROVENANCE_PROFILE_ROOT ?= $(SC2_COMBAT_739_PROFILE_DATA)
.PHONY: test-sc2-retail-combat-739-profiles
test-sc2-retail-combat-739-profiles: $(SC2_TEST_BINARY) $(BIN_DIR)/mpqtool$(EXE_EXT) install-share
	@mkdir -p "$(SC2_COMBAT_739_DIR)/supplemental/manifests"
	@set +e; status=0; for profile in swarm void; do \
	  roster="$(abspath $(SC2_COMBAT_739_DIR))/supplemental/manifests/$$profile-roster.txt"; \
	  buildings="$(abspath $(SC2_COMBAT_739_DIR))/supplemental/manifests/$$profile-buildings.txt"; \
	  report="$(abspath $(SC2_COMBAT_739_DIR))/supplemental/$$profile-weapons.tsv"; \
	  summary="$(abspath $(SC2_COMBAT_739_DIR))/supplemental/$$profile-summary.tsv"; \
	  gate="$(abspath $(SC2_COMBAT_739_DIR))/supplemental/$$profile-gate.tsv"; \
	  acceptance="$(abspath $(SC2_COMBAT_739_DIR))/supplemental/$$profile-acceptance.tsv"; \
	  python3 -B tools/sc2_retail_combat_739_profile_manifest.py -data "$(SC2_COMBAT_739_PROFILE_DATA)" --mpqtool "$(BIN_DIR)/mpqtool$(EXE_EXT)" --profile "$$profile" --roster-out "$$roster" --buildings-out "$$buildings" || { status=1; continue; }; \
	  SC2_RETAIL_CATALOG_PROFILE="$$profile" SC2_RETAIL_REQUIRE_FULL_INVENTORY=1 SC2_RETAIL_ROSTER_MANIFEST="$$roster" SC2_RETAIL_BUILDING_MANIFEST="$$buildings" SC2_RETAIL_WEAPON_REPORT_PATH="$$report" SC2_RETAIL_WEAPON_SUMMARY_PATH="$$summary" SC2_RETAIL_GATE_REPORT_PATH="$$gate" SC2_RETAIL_ACCEPTANCE_EXPECTED_PATH="$(abspath games/starcraft-2/game/tests/fixtures/sc2-retail-739-acceptance.tsv)" SC2_RETAIL_ACCEPTANCE_REPORT_PATH="$$acceptance" $(SC2_TEST_BINARY) -data "$(SC2_COMBAT_739_PROFILE_DATA)" +set sc2_catalog_profile "$$profile" +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test sc2_retail_combat_739.acceptance_census_records_all_slots_and_known_results; test_status=$$?; \
	  if [ $$test_status -ne 0 ]; then status=1; fi; \
	  lurker="$(abspath $(SC2_COMBAT_739_DIR))/supplemental/$$profile-lurker-acceptance.tsv"; \
	  SC2_RETAIL_CLIF_PATH="$(abspath $(SC2_COMBAT_739_CLIF))" SC2_RETAIL_ACCEPTANCE_EXPECTED_PATH="$(abspath games/starcraft-2/game/tests/fixtures/sc2-retail-739-acceptance.tsv)" SC2_RETAIL_ACCEPTANCE_REPORT_PATH="$$lurker" $(SC2_TEST_BINARY) -data "$(SC2_COMBAT_739_PROFILE_DATA)" +set sc2_catalog_profile "$$profile" +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test sc2_retail_combat_739.retail_lurker_cliff_gate_uses_casc_terrain_samples; \
	  if [ $$? -ne 0 ]; then status=1; fi; \
	  if [ "$$profile" = void ]; then colossus="$(abspath $(SC2_COMBAT_739_DIR))/supplemental/void-colossus-acceptance.tsv"; \
	    SC2_RETAIL_CATALOG_PROFILE=void SC2_RETAIL_ACCEPTANCE_EXPECTED_PATH="$(abspath games/starcraft-2/game/tests/fixtures/sc2-retail-739-acceptance.tsv)" SC2_RETAIL_ACCEPTANCE_REPORT_PATH="$$colossus" $(SC2_TEST_BINARY) -data "$(SC2_COMBAT_739_PROFILE_DATA)" +set sc2_catalog_profile void +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test sc2_retail_combat_739.void_colossus_thermal_lances_hits_primary_and_area_secondary; \
	    if [ $$? -ne 0 ]; then status=1; fi; \
	  fi; \
	done; exit $$status

.PHONY: test-sc2-retail-combat-739
test-sc2-retail-combat-739: $(SC2_TEST_BINARY) $(BIN_DIR)/mpqtool$(EXE_EXT) install-share test-sc2-retail-report-check test-sc2-retail-combat-739-check
	@mkdir -p "$(SC2_COMBAT_739_DIR)/liberty-acceptance-census"; \
	catalog_tmp=$$(mktemp -d "$(SC2_COMBAT_739_DIR)/.liberty-catalog.XXXXXX") || exit 1; \
	trap 'rm -rf "$$catalog_tmp"' EXIT; \
	set +e; status=0; \
	rm -f "$(SC2_COMBAT_739_DIR)/liberty-acceptance-census/weapons.tsv" "$(SC2_COMBAT_739_DIR)/liberty-acceptance-census/summary.tsv" "$(SC2_COMBAT_739_DIR)/liberty-acceptance-census/gate-activation.tsv" "$(SC2_COMBAT_739_DIR)/liberty-acceptance-census/liberty-acceptance.tsv" "$(SC2_COMBAT_739_DIR)/liberty-lurker-acceptance.tsv" "$(SC2_COMBAT_739_DIR)/magazine-acceptance.tsv" "$(SC2_COMBAT_739_DIR)/effects-acceptance.tsv" "$(SC2_COMBAT_739_DIR)/supplemental/swarm-weapons.tsv" "$(SC2_COMBAT_739_DIR)/supplemental/swarm-summary.tsv" "$(SC2_COMBAT_739_DIR)/supplemental/swarm-gate.tsv" "$(SC2_COMBAT_739_DIR)/supplemental/swarm-acceptance.tsv" "$(SC2_COMBAT_739_DIR)/supplemental/swarm-lurker-acceptance.tsv" "$(SC2_COMBAT_739_DIR)/supplemental/void-weapons.tsv" "$(SC2_COMBAT_739_DIR)/supplemental/void-summary.tsv" "$(SC2_COMBAT_739_DIR)/supplemental/void-gate.tsv" "$(SC2_COMBAT_739_DIR)/supplemental/void-acceptance.tsv" "$(SC2_COMBAT_739_DIR)/supplemental/void-lurker-acceptance.tsv" "$(SC2_COMBAT_739_DIR)/supplemental/void-colossus-acceptance.tsv"; \
	if [ -n "$(SC2_COMBAT_739_PROVENANCE_XML)" ]; then \
	  if [ -z "$(SC2_COMBAT_739_PROVENANCE_SCRIPTS)" ] || [ -z "$(SC2_COMBAT_739_PROVENANCE_PROFILE_ROOT)" ]; then \
	    echo "provenance regeneration requires SC2_COMBAT_739_PROVENANCE_SCRIPTS and SC2_COMBAT_739_PROVENANCE_PROFILE_ROOT" >&2; status=1; \
	  else python3 -B tools/sc2_retail_combat_739_provenance.py --xml-root "$(SC2_COMBAT_739_PROVENANCE_XML)" --scripts-root "$(SC2_COMBAT_739_PROVENANCE_SCRIPTS)" --profile-root "$(SC2_COMBAT_739_PROVENANCE_PROFILE_ROOT)" --source-version 5.0.17.98310 --out "$(SC2_COMBAT_739_PROVENANCE)" || status=1; fi; \
	fi; \
	$(MAKE) sc2-retail-roster-manifest SC2_ROSTER_DATA="$(SC2_ROSTER_DATA)" TESTS_DIR="$(SC2_COMBAT_739_DIR)/manifests" || status=1; \
	python3 -B tools/sc2_tech_tree_audit.py -data "$(SC2_ROSTER_DATA)" --mpqtool "$(BIN_DIR)/mpqtool$(EXE_EXT)" --liberty-only --out-dir "$$catalog_tmp/output" || status=1; \
	if [ -f "$(SC2_COMBAT_739_CLIF)" ]; then SC2_RETAIL_CATALOG_PROFILE=liberty SC2_RETAIL_CLIF_PATH="$(abspath $(SC2_COMBAT_739_CLIF))" SC2_RETAIL_REQUIRE_FULL_INVENTORY=1 SC2_RETAIL_ROSTER_MANIFEST="$(abspath $(SC2_COMBAT_739_DIR)/manifests/sc2-retail-roster-runtime.txt)" SC2_RETAIL_BUILDING_MANIFEST="$$catalog_tmp/output/liberty-engine-building-roster.txt" SC2_RETAIL_WEAPON_REPORT_PATH="$(abspath $(SC2_COMBAT_739_DIR)/liberty-acceptance-census/weapons.tsv)" SC2_RETAIL_WEAPON_SUMMARY_PATH="$(abspath $(SC2_COMBAT_739_DIR)/liberty-acceptance-census/summary.tsv)" SC2_RETAIL_GATE_REPORT_PATH="$(abspath $(SC2_COMBAT_739_DIR)/liberty-acceptance-census/gate-activation.tsv)" SC2_RETAIL_ACCEPTANCE_EXPECTED_PATH="$(abspath games/starcraft-2/game/tests/fixtures/sc2-retail-739-acceptance.tsv)" SC2_RETAIL_ACCEPTANCE_REPORT_PATH="$(abspath $(SC2_COMBAT_739_DIR)/liberty-acceptance-census/liberty-acceptance.tsv)" $(SC2_TEST_BINARY) -data "$(SC2_ROSTER_DATA)" +set sc2_catalog_profile liberty +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test 'sc2_retail_combat_739.*' || status=1; else echo "missing ZChar01 CLIF at $(SC2_COMBAT_739_CLIF); extract it from the supplied retail CASC data" >&2; status=1; fi; \
	$(MAKE) test-sc2-retail-magazines SC2_ROSTER_DATA="$(SC2_ROSTER_DATA)" SC2_COMBAT_739_DIR="$(SC2_COMBAT_739_DIR)" || status=1; \
	SC2_RETAIL_ACCEPTANCE_EXPECTED_PATH="$(abspath games/starcraft-2/game/tests/fixtures/sc2-retail-739-acceptance.tsv)" SC2_RETAIL_ACCEPTANCE_REPORT_PATH="$(abspath $(SC2_COMBAT_739_DIR)/effects-acceptance.tsv)" $(SC2_TEST_BINARY) -data "$(SC2_ROSTER_DATA)" +set sc2_catalog_profile liberty +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test 'sc2_unit_actions.retail_effects_*' || status=1; \
	$(MAKE) test-sc2-retail-combat-739-profiles SC2_COMBAT_739_PROFILE_DATA="$(SC2_COMBAT_739_PROFILE_DATA)" SC2_COMBAT_739_DIR="$(SC2_COMBAT_739_DIR)" || status=1; \
	if [ ! -f "$(SC2_COMBAT_739_PROVENANCE)" ]; then echo "missing CASC provenance JSON at $(SC2_COMBAT_739_PROVENANCE); set SC2_COMBAT_739_PROVENANCE_XML and SC2_COMBAT_739_PROVENANCE_SCRIPTS (profile root defaults to SC2_COMBAT_739_PROFILE_DATA)" >&2; status=1; fi; \
	python3 -B tools/sc2_retail_combat_739_check.py --baseline "$(SC2_RETAIL_BASELINE_WEAPONS)" --raw-baseline "games/starcraft-2/game/tests/fixtures/sc2-retail-739-raw-baseline.tsv" --current "$(SC2_COMBAT_739_DIR)/liberty-acceptance-census/weapons.tsv" --expected "games/starcraft-2/game/tests/fixtures/sc2-retail-739-acceptance.tsv" --evidence "$(SC2_COMBAT_739_DIR)/liberty-acceptance-census/liberty-acceptance.tsv" --evidence "$(SC2_COMBAT_739_DIR)/magazine-acceptance.tsv" --evidence "$(SC2_COMBAT_739_DIR)/effects-acceptance.tsv" --evidence "$(SC2_COMBAT_739_DIR)/supplemental/swarm-acceptance.tsv" --evidence "$(SC2_COMBAT_739_DIR)/supplemental/swarm-lurker-acceptance.tsv" --evidence "$(SC2_COMBAT_739_DIR)/supplemental/void-acceptance.tsv" --evidence "$(SC2_COMBAT_739_DIR)/supplemental/void-lurker-acceptance.tsv" --evidence "$(SC2_COMBAT_739_DIR)/supplemental/void-colossus-acceptance.tsv" --provenance "$(SC2_COMBAT_739_PROVENANCE)" || status=1; \
	exit $$status

.PHONY: test-sc2-retail-combat-739-check
test-sc2-retail-combat-739-check:
	python3 -B tools/test_sc2_retail_combat_739_check.py

# Optional real campaign MapInit coverage; requires retail Galaxy libraries and TRaynor01.
SC2_CAMPAIGN_DATA ?= data/StarCraft2
.PHONY: test-sc2-retail-startup
test-sc2-retail-startup: $(SC2_TEST_BINARY) install-share
	@test -n "$(SC2_STARTUP_DATA)" || { echo "set SC2_STARTUP_DATA to a staged StarCraft II data root" >&2; exit 2; }
	@test -n "$(SC2_STARTUP_MAP)" || { echo "set SC2_STARTUP_MAP to a map path relative to SC2_STARTUP_DATA" >&2; exit 2; }
	@test -n "$(SC2_STARTUP_PROFILE)" || { echo "set SC2_STARTUP_PROFILE to the map's catalog profile" >&2; exit 2; }
	@test -f "$(SC2_STARTUP_DATA)/$(SC2_STARTUP_MAP)" || { echo "SC2_STARTUP_MAP does not exist below SC2_STARTUP_DATA: $(SC2_STARTUP_DATA)/$(SC2_STARTUP_MAP)" >&2; exit 2; }
	@mkdir -p "$(TESTS_DIR)"
	@bank_dir=$$(mktemp -d "$(TESTS_DIR)/.retail-startup-banks.XXXXXX") || exit 1; trap 'rm -rf "$$bank_dir"' EXIT; \
	SC2_BANK_DIR="$$bank_dir" $(SC2_TEST_BINARY) -data "$(SC2_STARTUP_DATA)" +set sc2_catalog_profile "$(SC2_STARTUP_PROFILE)" +dedicated 1 +map "$(SC2_STARTUP_MAP)" +com_frame_limit 1 +test 'sc2_retail_startup.*'

.PHONY: test-sc2-campaign
test-sc2-campaign: $(SC2_TEST_BINARY) install-share
	@test -f "$(SC2_CAMPAIGN_DATA)/Maps/Campaign/TRaynor01.SC2Map" || { echo "SC2_CAMPAIGN_DATA is missing Maps/Campaign/TRaynor01.SC2Map: $(SC2_CAMPAIGN_DATA)" >&2; exit 2; }
	@mkdir -p "$(TESTS_DIR)"
	@if [ -n "$$SC2_BANK_DIR" ]; then \
		$(SC2_TEST_BINARY) -data "$(SC2_CAMPAIGN_DATA)" +dedicated 1 +map Maps/Campaign/TRaynor01.SC2Map +com_frame_limit 1 +test 'sc2_campaign.*' && \
		$(SC2_TEST_BINARY) -data "$(SC2_CAMPAIGN_DATA)" +dedicated 1 +map Maps/Campaign/TRaynor01.SC2Map +com_frame_limit 1 +test 'sc2_campaign_bank.*'; \
	else bank_dir=$$(mktemp -d "$(TESTS_DIR)/.campaign-banks.XXXXXX") || exit 1; trap 'rm -rf "$$bank_dir"' EXIT; \
		SC2_BANK_DIR="$$bank_dir" $(SC2_TEST_BINARY) -data "$(SC2_CAMPAIGN_DATA)" +dedicated 1 +map Maps/Campaign/TRaynor01.SC2Map +com_frame_limit 1 +test 'sc2_campaign.*' && \
		SC2_BANK_DIR="$$bank_dir" $(SC2_TEST_BINARY) -data "$(SC2_CAMPAIGN_DATA)" +dedicated 1 +map Maps/Campaign/TRaynor01.SC2Map +com_frame_limit 1 +test 'sc2_campaign.*' && \
		SC2_BANK_DIR="$$bank_dir" $(SC2_TEST_BINARY) -data "$(SC2_CAMPAIGN_DATA)" +dedicated 1 +map Maps/Campaign/TRaynor01.SC2Map +com_frame_limit 1 +test 'sc2_campaign_bank.*'; fi

.PHONY: test-sc2-userdata-retail
test-sc2-userdata-retail: $(SC2_TEST_BINARY) install-share
	@mkdir -p "$(TESTS_DIR)"
	@bank_dir=$$(mktemp -d "$(TESTS_DIR)/.userdata-banks.XXXXXX") || exit 1; trap 'rm -rf "$$bank_dir"' EXIT; \
	SC2_BANK_DIR="$$bank_dir" $(SC2_TEST_BINARY) -data "$(SC2_COMBAT_739_PROFILE_DATA)" +set sc2_catalog_profile swarmstory +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test sc2_userdata.swarmstory_maps_catalog_uses_retail_fields_and_arrays

.PHONY: test-sc2-galaxy-audit
test-sc2-galaxy-audit:
	python3 tests/test_galaxy_audit.py
	python3 tests/test_sc2_galaxy_map_audit.py

.PHONY: test-sc2-unit-catalog-audit
test-sc2-unit-catalog-audit:
	python3 tests/test_sc2_unit_catalog_audit.py
	python3 tests/test_sc2_retail_roster_manifest.py

.PHONY: test-sc2-tech-tree-parser
test-sc2-tech-tree-parser:
	python3 tests/test_sc2_tech_tree_audit.py
	python3 tests/test_sc2_unit_action_report.py

# Opt-in retail catalogs and server-command sweep. Reports are kept under build/reports.
SC2_TECH_TREE_DATA ?= data/StarCraft2
SC2_TECH_TREE_RUN_ID := $(shell date -u +%Y%m%dT%H%M%SZ)
SC2_TECH_TREE_REPORT_DIR ?= build/reports/sc2/tech-tree-$(SC2_TECH_TREE_RUN_ID)
SC2_TECH_TREE_SOURCE_VERSION ?=
SC2_TECH_TREE_CHAIN_CSV_PATH ?= $(SC2_TECH_TREE_REPORT_DIR)/unlock-sequences.csv
.PHONY: test-sc2-retail-tech-tree-audit
test-sc2-retail-tech-tree-audit: $(SC2_TEST_BINARY) $(BIN_DIR)/mpqtool$(EXE_EXT) install-share
	@test -d "$(SC2_TECH_TREE_DATA)/Mods/Core.SC2Mod" || { echo "SC2_TECH_TREE_DATA is not a StarCraft II data root: $(SC2_TECH_TREE_DATA)" >&2; exit 2; }
	python3 -B tools/sc2_tech_tree_audit.py -data "$(SC2_TECH_TREE_DATA)" --mpqtool "$(BIN_DIR)/mpqtool$(EXE_EXT)" --liberty-only $(if $(SC2_TECH_TREE_SOURCE_VERSION),--source-version "$(SC2_TECH_TREE_SOURCE_VERSION)",) --out-dir "$(SC2_TECH_TREE_REPORT_DIR)"
	@set +e; failures=0; SC2_TECH_TREE_BUILDINGS_PATH="$(abspath $(SC2_TECH_TREE_REPORT_DIR))/liberty-engine-building-roster.txt" SC2_TECH_TREE_RUNTIME_CSV_PATH="$(abspath $(SC2_TECH_TREE_REPORT_DIR))/building-runtime.csv" $(SC2_TEST_BINARY) -data "$(SC2_TECH_TREE_DATA)" +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test 'sc2_tech_tree_retail.structure_card_dispatch_audit'; code=$$?; if [ $$code -ne 0 ]; then failures=1; fi; $(SC2_TEST_BINARY) -data "$(SC2_TECH_TREE_DATA)" +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test 'sc2_tech_tree_retail.defensive_turret_fires'; code=$$?; if [ $$code -ne 0 ]; then failures=1; fi; SC2_TECH_TREE_CHAIN_CSV_PATH="$(abspath $(SC2_TECH_TREE_CHAIN_CSV_PATH))" $(SC2_TEST_BINARY) -data "$(SC2_TECH_TREE_DATA)" +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test 'sc2_tech_tree_retail.unlock_sequences'; code=$$?; if [ $$code -ne 0 ]; then failures=1; fi; SC2_TECH_TREE_NATIVE_CSV_PATH="$(abspath $(SC2_TECH_TREE_REPORT_DIR))/techtree-native.csv" $(SC2_TEST_BINARY) -data "$(SC2_TECH_TREE_DATA)" +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test 'sc2_tech_tree_retail.techtree_native_probe'; code=$$?; if [ $$code -ne 0 ]; then failures=1; fi; exit $$failures

SC2_UNIT_ACTION_MATRIX_PATH ?= build/reports/sc2/unit-actions.tsv
SC2_UNIT_ACTION_REPORT_PATH ?= build/reports/sc2/unit-actions.md
SC2_UNIT_ACTION_EFFECT_PATH ?= build/reports/sc2/unit-effects.tsv
.PHONY: test-sc2-retail-unit-actions
test-sc2-retail-unit-actions: $(SC2_TEST_BINARY) sc2-retail-roster-manifest install-share
	@mkdir -p "$(dir $(SC2_UNIT_ACTION_MATRIX_PATH))" "$(dir $(SC2_UNIT_ACTION_REPORT_PATH))"
	@mkdir -p "$(dir $(SC2_UNIT_ACTION_EFFECT_PATH))"
	@set +e; SC2_RETAIL_ROSTER_MANIFEST="$(abspath $(SC2_RETAIL_ROSTER_MANIFEST))" SC2_UNIT_ACTION_MATRIX_PATH="$(abspath $(SC2_UNIT_ACTION_MATRIX_PATH))" SC2_UNIT_ACTION_EFFECT_PATH="$(abspath $(SC2_UNIT_ACTION_EFFECT_PATH))" $(SC2_TEST_BINARY) -data "$(SC2_ROSTER_DATA)" +dedicated 1 +map Maps/TerranTest.SC2Components +com_frame_limit 1 +test 'sc2_unit_actions.*'; test_status=$$?; python3 tools/sc2_unit_action_report.py "$(SC2_UNIT_ACTION_MATRIX_PATH)" "$(SC2_UNIT_ACTION_REPORT_PATH)" --effects "$(SC2_UNIT_ACTION_EFFECT_PATH)"; report_status=$$?; if [ $$test_status -ne 0 ]; then exit $$test_status; else exit $$report_status; fi

.PHONY: test-sc2-parity
test-sc2-parity: mpqtool
	python3 tests/test_sc2_parity_maps.py

$(BIN_DIR)/test_sc2$(EXE_EXT): $(wildcard $(SC2_DIR)/renderer/sc2/*.h) renderer/r_cliff.h
$(RENDERER_SC2_LIB): $(wildcard $(SC2_DIR)/renderer/sc2/*.h) renderer/r_cliff.h

$(RENDERER_SC2_LIB): renderer/r_game.h

$(GAME_SC2_TEST_LIB): $(RENDERER_SC2_LIB)

# Galaxy runs the SC2 host and catalog readers against the shared JASS runtime.
$(eval $(call test_schema,test-galaxy,$(SHARED_LIB) $(JASS_LIB),$(SC2_TEST_CFLAGS) -I$(WC3_DIR) -I$(WC3_DIR)/game -I$(WC3_DIR)/game/api -DBZ_TESTS,$(BIN_DIR)/test_galaxy$(EXE_EXT),tests/test_runner.c tests/test_galaxy.c $(SC2_DIR)/game/galaxy/galaxy_host.c $(SC2_DIR)/game/galaxy/galaxy_ui_state.c $(SC2_DIR)/game/galaxy/galaxy_techtree_state.c $(SC2_DIR)/common/sc2_map.c common/mpq.c,-lshared -ljass -lm -lz,))
$(BIN_DIR)/test_galaxy$(EXE_EXT): $(SC2_GAME_HEADERS) $(SC2_COMMON_HEADERS) $(wildcard tests/test_galaxy_*.h)
