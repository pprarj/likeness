cmake_minimum_required(VERSION 3.21)

# ---------------------------------------------------------------------------
# Likeness - description-driven RaceMenu chargen preset generator
# Spike do aplicador (c4): prova minima de escrita via SKEE BodyMorph, com
# spec chumbado (the early research notes, recomendacao de spike).
#
# Build pattern shared with the sibling SKSE projects (CMake + vcpkg manifest +
# CommonLibSSE-NG as a submodule).
# ---------------------------------------------------------------------------

project(
    Likeness
    VERSION 1.3.0
    LANGUAGES CXX
)

# CommonLibSSE-NG requires C++23.
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Version.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/Version.h"
    @ONLY
)

# CommonLibSSE-NG comes from the git submodule at extern/commonlibsse-ng
# (alandtse/CommonLibVR, branch ng), pinned to v6.7.1. The pin is this
# project's own and is stated here as a version, not as "whatever the sibling
# project uses" - the previous wording named v4.39.2 by way of Lodestone-dll
# and went stale the moment that project moved.
# Rationale for submodule + vcpkg (instead of the colorglass vcpkg port,
# abandoned upstream): it is the path the pinned tag's own test_consumer
# documents.
#
# ENABLE_SKYRIM_VR is forced OFF: Likeness targets SE 1.5.97 + AE 1.6.x only
# (the project rules), no VR. This also avoids needing the nested openvr
# submodule, which was not initialized when this was vendored.
set(BUILD_TESTS OFF CACHE BOOL "Disable CommonLibSSE-NG tests in consumer" FORCE)
set(ENABLE_SKYRIM_VR OFF CACHE BOOL "Likeness does not target VR" FORCE)
add_subdirectory(extern/commonlibsse-ng EXCLUDE_FROM_ALL)

include(extern/commonlibsse-ng/cmake/CommonLibSSE.cmake)

# nlohmann-json (vcpkg): full-fidelity JSON parse/serialize for the .jslot
# preset model (src/Core/Jslot.*). Chosen over hand-rolled JSON because the
# .jslot round-trip self-test demands exact semantic preservation of a
# third-party format; see D008.
find_package(nlohmann_json CONFIG REQUIRED)

# add_commonlibsse_plugin creates the DLL target, wires up CommonLibSSE
# linkage, and auto-generates the SKSE version boilerplate, which is dropped
# right below in favour of src/PluginDeclaration.cpp (D063).
# Output file will be Likeness.dll.
add_commonlibsse_plugin(
    ${PROJECT_NAME}
    AUTHOR "Awrawra"
    SOURCES
        src/plugin.cpp
        src/PluginDeclaration.cpp
        src/Api/Api.cpp
        src/Api/ApiCore.cpp
        src/Core/ActorSliders.cpp
        src/Core/Applier.cpp
        src/Core/AttrSpec.cpp
        src/Core/Catalog.cpp
        src/Core/CatalogModel.cpp
        src/Core/HairBank.cpp
        src/Core/HairLength.cpp
        src/Core/Jslot.cpp
        src/Core/KeepCurrent.cpp
        src/Core/KeyNames.cpp
        src/Core/LiveCatalog.cpp
        src/Core/LlmCore.cpp
        src/Core/LlmTransport.cpp
        src/Core/Log.cpp
        src/Core/Packs.cpp
        src/Core/MorphTargets.cpp
        src/Core/Overlay.cpp
        src/Core/Parser.cpp
        src/Core/PlayerTints.cpp
        src/Core/ParserVocab.cpp
        src/Core/RandomSpec.cpp
        src/Core/RuleParser.cpp
        src/Core/PresetExport.cpp
        src/Core/PresetFiles.cpp
        src/Core/PresetLifetime.cpp
        src/Core/PresetNaming.cpp
        src/Core/RegenBench.cpp
        src/Core/Resolver.cpp
        src/Core/ResultPayload.cpp
        src/Core/SliderCatalog.cpp
        src/Core/SpecMerge.cpp
        src/Core/TriFile.cpp
        src/Panel/MagelightBackend.cpp
        src/Panel/MenuState.cpp
        src/Panel/Panel.cpp
        src/Panel/PrismaBackend.cpp
        src/Panel/RaceMenuShield.cpp
)

# Drop the generated declaration (__LikenessPlugin.cpp): PluginDeclaration.cpp defines
# SKSEPlugin_Version instead, and two definitions would not link.
get_target_property(Likeness_sources ${PROJECT_NAME} SOURCES)
list(REMOVE_ITEM Likeness_sources "${CMAKE_CURRENT_BINARY_DIR}/__LikenessPlugin.cpp")
set_target_properties(${PROJECT_NAME} PROPERTIES SOURCES "${Likeness_sources}")

target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_23)
target_link_libraries(${PROJECT_NAME} PRIVATE nlohmann_json::nlohmann_json)

# ---------------------------------------------------------------------------
# Offline test harness: pure-logic tests that never touch the engine.
# jslot_tests runs the mandatory .jslot round-trip self-test against the real
# RaceMenu-produced fixtures in tests/fixtures/ (the project rules) plus
# the writer validation unit tests. Compiles Jslot.cpp standalone - that file
# must never grow an engine/CommonLib dependency.
# ---------------------------------------------------------------------------
add_executable(jslot_tests
    tests/jslot_roundtrip_test.cpp
    src/Core/Jslot.cpp
)
target_compile_features(jslot_tests PRIVATE cxx_std_23)
target_include_directories(jslot_tests PRIVATE src)
target_link_libraries(jslot_tests PRIVATE nlohmann_json::nlohmann_json)

# resolver_tests: the Fase 4 unit suite (attribute spec + deterministic
# resolver). Same pure-logic rule as jslot_tests: no engine dependency.
add_executable(resolver_tests
    tests/resolver_test.cpp
    src/Core/AttrSpec.cpp
    src/Core/CatalogModel.cpp
    src/Core/HairBank.cpp
    src/Core/HairLength.cpp
    src/Core/Jslot.cpp
    src/Core/MorphTargets.cpp
    src/Core/Packs.cpp
    src/Core/ParserVocab.cpp
    src/Core/Resolver.cpp
    src/Core/SliderCatalog.cpp
)
target_compile_features(resolver_tests PRIVATE cxx_std_23)
target_include_directories(resolver_tests PRIVATE src)
target_link_libraries(resolver_tests PRIVATE nlohmann_json::nlohmann_json)

# keep_current_tests: Core/KeepCurrent - the character's own state kept for
# what the description leaves out (D094, D095), and the .jslot round-trip of
# a merged preset. Pure logic like resolver_tests. Also links the payload and
# the API's pure half for the Next walk end to end (D134).
add_executable(keep_current_tests
    tests/keep_current_test.cpp
    src/Api/ApiCore.cpp
    src/Core/AttrSpec.cpp
    src/Core/CatalogModel.cpp
    src/Core/HairBank.cpp
    src/Core/HairLength.cpp
    src/Core/Jslot.cpp
    src/Core/KeepCurrent.cpp
    src/Core/KeyNames.cpp
    src/Core/MorphTargets.cpp
    src/Core/Packs.cpp
    src/Core/ParserVocab.cpp
    src/Core/PresetNaming.cpp
    src/Core/Resolver.cpp
    src/Core/ResultPayload.cpp
    src/Core/SliderCatalog.cpp
)
target_compile_features(keep_current_tests PRIVATE cxx_std_23)
target_include_directories(keep_current_tests PRIVATE src ../api)
target_link_libraries(keep_current_tests PRIVATE nlohmann_json::nlohmann_json)

# parser_tests: the Fase 7 unit suite - catalog-derived vocabulary, the
# deterministic rule parser, and the PURE half of the llm backend (privacy
# gate, prompt body, response validation). LlmTransport (WinHTTP) is runtime
# only and deliberately NOT here.
add_executable(parser_tests
    tests/parser_test.cpp
    src/Core/AttrSpec.cpp
    src/Core/CatalogModel.cpp
    src/Core/HairBank.cpp
    src/Core/LlmCore.cpp
    src/Core/ParserVocab.cpp
    src/Core/RuleParser.cpp
)
target_compile_features(parser_tests PRIVATE cxx_std_23)
target_include_directories(parser_tests PRIVATE src)
target_link_libraries(parser_tests PRIVATE nlohmann_json::nlohmann_json)

# random_spec_tests: the "random preset" feature suite - Core/RandomSpec
# sampling from the same catalog/vocabulary the resolver understands, plus
# the Resolver.h accessor functions (KnownDescriptorNames/
# KnownNamedColorNames/KnownSkinToneNames) it depends on. Same pure-logic
# rule as the other suites: no engine dependency.
add_executable(random_spec_tests
    tests/random_spec_test.cpp
    src/Core/AttrSpec.cpp
    src/Core/CatalogModel.cpp
    src/Core/HairBank.cpp
    src/Core/HairLength.cpp
    src/Core/Jslot.cpp
    src/Core/MorphTargets.cpp
    src/Core/Packs.cpp
    src/Core/ParserVocab.cpp
    src/Core/RandomSpec.cpp
    src/Core/Resolver.cpp
    src/Core/SliderCatalog.cpp
)
target_compile_features(random_spec_tests PRIVATE cxx_std_23)
target_include_directories(random_spec_tests PRIVATE src)
target_link_libraries(random_spec_tests PRIVATE nlohmann_json::nlohmann_json)

# iteration_tests: the Fase 8 unit suite - delta merge (SpecMerge) and
# saved-preset name sanitization (PresetNaming). Same pure-logic rule.
add_executable(iteration_tests
    tests/iteration_test.cpp
    src/Core/AttrSpec.cpp
    src/Core/PresetNaming.cpp
    src/Core/SpecMerge.cpp
)
target_compile_features(iteration_tests PRIVATE cxx_std_23)
target_include_directories(iteration_tests PRIVATE src)
target_link_libraries(iteration_tests PRIVATE nlohmann_json::nlohmann_json)

# keyname_tests: the DirectInput key-name table (Core/KeyNames) that backs
# the "overlayHotkey" config setting. Pure logic, no engine dependency and
# no JSON - the whole point of the module is that a wrong entry here binds
# the player to a key they did not ask for, silently, and only an in-game
# round would ever notice. The round-trip check over the full table is what
# makes a typo in a scancode fail here instead.
add_executable(keyname_tests
    tests/keyname_test.cpp
    src/Core/KeyNames.cpp
)
target_compile_features(keyname_tests PRIVATE cxx_std_23)
target_include_directories(keyname_tests PRIVATE src)

# trifilter_tests: the extended-slider .tri filter (Core/TriFile reader and
# Core/MorphTargets). Synthetic cases always run; the real-file cases read
# third-party fixtures under tests/fixtures/tri/ and skip when absent. Run from
# plugin-skse/.
add_executable(trifilter_tests
    tests/trifilter_test.cpp
    src/Core/MorphTargets.cpp
    src/Core/SliderCatalog.cpp
    src/Core/TriFile.cpp
)
target_compile_features(trifilter_tests PRIVATE cxx_std_23)
target_include_directories(trifilter_tests PRIVATE src)

# settled_read_tests: Panel/SettledRead.h, the "read after the task queue turned
# over" helper behind the focus diagnostics. Header-only and pure: the queue is
# a parameter, the tests drive a fake one that drains like SKSE's.
add_executable(settled_read_tests
    tests/settled_read_test.cpp
)
target_compile_features(settled_read_tests PRIVATE cxx_std_23)
target_include_directories(settled_read_tests PRIVATE src)

# cancelable_delay_tests: Core/CancelableDelay.h, the deadline of the extended
# slider read that is called off when the read settles (B13 item 1). Header-only.
add_executable(cancelable_delay_tests
    tests/cancelable_delay_test.cpp
)
target_compile_features(cancelable_delay_tests PRIVATE cxx_std_23)
target_include_directories(cancelable_delay_tests PRIVATE src)

# hotkey_gate_tests: Core/HotkeyGate.h, when a press of the overlay hotkey acts
# (open on the key up, close on the key down; B14). Header-only.
add_executable(hotkey_gate_tests
    tests/hotkey_gate_test.cpp
)
target_compile_features(hotkey_gate_tests PRIVATE cxx_std_23)
target_include_directories(hotkey_gate_tests PRIVATE src)

# panel_focus_tests: Panel/FocusWatch.h (does the panel still have the focus)
# and Panel/MouseShield.h (which mouse events the menu under it may not see).
# Header-only.
add_executable(panel_focus_tests
    tests/panel_focus_test.cpp
)
target_compile_features(panel_focus_tests PRIVATE cxx_std_23)
target_include_directories(panel_focus_tests PRIVATE src)

# bench_keys_tests: Core/BenchKeys.h, what a key down does in the input sink -
# the overlay hotkey first, the old bench keys only with "benchKeys" on (D107).
# Header-only.
add_executable(bench_keys_tests
    tests/bench_keys_test.cpp
)
target_compile_features(bench_keys_tests PRIVATE cxx_std_23)
target_include_directories(bench_keys_tests PRIVATE src)

# tint_offsets_tests: Core/TintOffsets.h, where the player's tint list lives in
# PlayerCharacter on each game runtime (1.7.99 moved it; D106). Header-only.
add_executable(tint_offsets_tests
    tests/tint_offsets_test.cpp
)
target_compile_features(tint_offsets_tests PRIVATE cxx_std_23)
target_include_directories(tint_offsets_tests PRIVATE src)

# api_tests: the plugin API's pure half (Api/ApiCore: the JSON response, the
# settings schema and store, the writer round-trip on a written preset) plus a
# compile check that api/LikenessAPI.h stands alone. No engine dependency.
# Run from plugin-skse/ (it reads tests/fixtures/).
add_executable(api_tests
    tests/api_test.cpp
    src/Api/ApiCore.cpp
    src/Core/Jslot.cpp
    src/Core/KeyNames.cpp
    src/Core/PresetNaming.cpp
)
target_compile_features(api_tests PRIVATE cxx_std_23)
target_include_directories(api_tests PRIVATE src ../api)
target_link_libraries(api_tests PRIVATE nlohmann_json::nlohmann_json)

# preset_lifetime_tests: Core/PresetLifetime - which presets Likeness deletes
# when RaceMenu closes (passage files, only while unchanged) and when Save as
# asks before overwriting (D111). Pure logic.
add_executable(preset_lifetime_tests
    tests/preset_lifetime_test.cpp
    src/Core/PresetFiles.cpp
    src/Core/PresetLifetime.cpp
)
target_compile_features(preset_lifetime_tests PRIVATE cxx_std_23)
target_include_directories(preset_lifetime_tests PRIVATE src)

# packs_tests: K5 suite - descriptor packs as data, ecosystem packs, token
# matching, output marks, ranked head-part candidates. Run from plugin-skse/.
add_executable(packs_tests
    tests/packs_test.cpp
    src/Core/AttrSpec.cpp
    src/Core/CatalogModel.cpp
    src/Core/HairBank.cpp
    src/Core/HairLength.cpp
    src/Core/Jslot.cpp
    src/Core/MorphTargets.cpp
    src/Core/Packs.cpp
    src/Core/ParserVocab.cpp
    src/Core/RandomSpec.cpp
    src/Core/Resolver.cpp
    src/Core/ResultPayload.cpp
    src/Core/SliderCatalog.cpp
)
target_compile_features(packs_tests PRIVATE cxx_std_23)
target_include_directories(packs_tests PRIVATE src)
target_link_libraries(packs_tests PRIVATE nlohmann_json::nlohmann_json)

# Where the generated Version.h is found by #include "Version.h". ../api holds
# the public header api/LikenessAPI.h (MIT), included as "LikenessAPI.h".
target_include_directories(${PROJECT_NAME} PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
    src
    extern
    ../api
)

# PCH.h is mandatory for CommonLibSSE-NG. Force-included in every file of the
# target, it brings in the CommonLib headers before Relocation.h gets parsed.
target_precompile_headers(${PROJECT_NAME} PRIVATE src/PCH.h)

# ---------------------------------------------------------------------------
# Copies the DLL to this project's own SKSE/Plugins/ after each build.
#
# Unlike Lodestone-dll (a shared framework consumed by sibling mod DEV
# folders), Likeness deploys to itself: this project's own directory tree
# mirrors Data/SKSE/Plugins/ (the project rules), so the deploy target is
# the project's own SKSE/Plugins/, not another mod's folder.
#
# LIKENESS_OUTPUT_FOLDER is overridable: pass -DLIKENESS_OUTPUT_FOLDER=... on
# the CMake command line, or set it in the environment. Set it to an empty
# string to skip deploy entirely.
# ---------------------------------------------------------------------------
if(NOT DEFINED LIKENESS_OUTPUT_FOLDER AND DEFINED ENV{LIKENESS_OUTPUT_FOLDER})
    set(LIKENESS_OUTPUT_FOLDER "$ENV{LIKENESS_OUTPUT_FOLDER}")
endif()

# ---------------------------------------------------------------------------
# Reproducible build of the shipped DLL.
#
# Without /Brepro the linker stamps the wall clock into the PE TimeDateStamp -
# once in the COFF header and once more in the IMAGE_DEBUG_DIRECTORY entry that
# mirrors it. Two clean builds of identical source then differ, which breaks
# any comparison by hash: a different hash stops proving a different source.
#
# It also defeats the copy_if_different below. Those bytes differ on every
# link, so the deploy never skips - every build rewrites the installed DLL,
# including a build that changed nothing. With the game running that copy hits
# a locked file, and with a measurement in progress it swaps the binary under
# the session that is measuring it.
#
# /Brepro replaces the timestamp with a value derived from the link inputs, so
# rebuilding a given commit reproduces the same bytes.
#
# Applied only to the plugin DLL: it is the distributed artifact. A test
# executable never ships and nobody compares its hash.
#
# Measured (2026-08): two clean builds of identical source differed by 4 bytes
# out of 724992, and every one of them was a timestamp.
# ---------------------------------------------------------------------------
if(MSVC)
    target_link_options(${PROJECT_NAME} PRIVATE "/Brepro")
endif()

if(NOT DEFINED LIKENESS_OUTPUT_FOLDER)
    set(LIKENESS_OUTPUT_FOLDER "${CMAKE_CURRENT_SOURCE_DIR}/../../SKSE/Plugins")
endif()

if(LIKENESS_OUTPUT_FOLDER)
    message(STATUS "DLL deploy folder: ${LIKENESS_OUTPUT_FOLDER}")
    add_custom_command(
        TARGET ${PROJECT_NAME}
        POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${LIKENESS_OUTPUT_FOLDER}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:${PROJECT_NAME}>" "${LIKENESS_OUTPUT_FOLDER}"
        VERBATIM
    )
    # This folder mirrors Data/SKSE/Plugins/ and is what actually gets zipped
    # for the Nexus upload (there is no separate packaging step - see
    # D037). A Debug build deployed here links against the
    # debug CRT (ucrtbased.dll, MSVCP140D.dll, VCRUNTIME140D.dll,
    # VCRUNTIME140_1D.dll), which normal players never have installed - it
    # fails to load with SKSE Plugin Loader error 0000007E
    # (ERROR_MOD_NOT_FOUND). Always print which config was just deployed so
    # a Debug build never silently becomes the shipped file again.
    add_custom_command(
        TARGET ${PROJECT_NAME}
        POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E echo
            "*** Likeness.dll deploy: config=$<CONFIG> -> ${LIKENESS_OUTPUT_FOLDER} -- if config is Debug, this build links the debug CRT and must NEVER be packaged for Nexus; rebuild --config Release before zipping a release. ***"
        VERBATIM
    )
endif()
