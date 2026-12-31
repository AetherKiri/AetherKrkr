cmake_minimum_required(VERSION 3.16)
project(TestPlugins LANGUAGES CXX)

# Self-contained layout: this directory was extracted from the AetherKiri
# checkout's tests/unit-tests/plugins; engine paths are repository-root
# relative and the suite is wired by the consuming checkout's
# tests/CMakeLists.txt (which also provides TEST_CONFIG_DIR for the shared
# test_config.h).
get_filename_component(KRKR2_TESTS_ROOT
    "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)

# TVPTransformText/TVPPrefetchText live in the consuming checkout's
# engine_api (Phase 2d): these standalone krkr2 tests link krkr2core without
# engine_api, so the runtime-neutral transform hook is compiled directly into
# them (the header path arrives through core_utils_module's public includes).
# The source path is injected by the consuming AetherKiri build.
if(NOT DEFINED KRKR2_TEXT_TRANSFORM_SOURCE)
    message(FATAL_ERROR
        "krkr2 plugin tests require KRKR2_TEXT_TRANSFORM_SOURCE: point it "
        "at the engine_api src/TextTransform.cpp of the consuming AetherKiri "
        "checkout")
endif()
set(_ENGINE_API_TEXT_TRANSFORM_SOURCE "${KRKR2_TEXT_TRANSFORM_SOURCE}")

add_executable(motionplayer-dll
    main.cpp
    runtime-shutdown.cpp
    motionplayer-dll.cpp
    movie-playback.cpp
    psb-media.cpp
    registry.cpp
    kbad-data-pack.cpp
    textrender-timing.cpp
    text-stream.cpp
    xp3-cx-decoder.cpp
    hxv4-filter-registration.cpp
    font-compat.cpp
    font-baseline.cpp
    godot-texture.cpp
    godot-runtime-timing.cpp
    krkrgles-aliases.cpp
    kag-load-contract.cpp
    kirikiroid-patch.cpp
    decode-arena.cpp
    tlg-slide.cpp
    render-simd.cpp
    script-compatibility.cpp
    project-storage.cpp
)

set(_KRKR2PLUGIN_LINK_ITEM "$<LINK_LIBRARY:WHOLE_ARCHIVE,krkr2plugin>")

target_sources(motionplayer-dll PRIVATE ${_ENGINE_API_TEXT_TRANSFORM_SOURCE})

target_link_libraries(motionplayer-dll
    PRIVATE
        Catch2::Catch2
    PUBLIC
        krkr2core
        ${_KRKR2PLUGIN_LINK_ITEM}
)

target_include_directories(motionplayer-dll PRIVATE
    "${TEST_CONFIG_DIR}"
    "${KRKR2_TESTS_ROOT}/core/visual"
    "${KRKR2_TESTS_ROOT}/plugins"
)

if(AETHERKIRI_INTERNAL_ENABLED)
    find_package(lz4 CONFIG REQUIRED)
    target_link_libraries(motionplayer-dll PRIVATE lz4::lz4)
    target_compile_definitions(motionplayer-dll PRIVATE
        AETHERKIRI_EXPECT_INTERNAL_EMOTE=1)
endif()

if(AETHERKIRI_INTERNAL_ENABLED AND NOT BUILD_GPU_BRIDGE)
    target_compile_definitions(motionplayer-dll PRIVATE
        AETHERKIRI_EXPECT_INTERNAL_GRAPHICS=1)
endif()

if(AETHERKIRI_INTERNAL_ENABLED AND COMMAND aetherinternal_extend_krkr2plugin_tests)
    aetherinternal_extend_krkr2plugin_tests(motionplayer-dll)
endif()

catch_discover_tests(motionplayer-dll)

# Startup initializes process-wide storage paths. Keep its temporary project
# separate from the plugin suite, which retains a shared TJS world.
add_executable(startup-script-contract main.cpp startup-script.cpp sibling-archives.cpp
    windowex-lifecycle.cpp
    ${_ENGINE_API_TEXT_TRANSFORM_SOURCE})
find_package(LibArchive REQUIRED)
target_link_libraries(startup-script-contract PRIVATE Catch2::Catch2 krkr2core LibArchive::LibArchive
    ${_KRKR2PLUGIN_LINK_ITEM})
catch_discover_tests(startup-script-contract)

# Isolate registration-order tests from the shared plugin world used by the
# larger suite: these deliberately load and unload the graphics module.
add_executable(gles-load-order main.cpp gles-load-order.cpp
    ${_ENGINE_API_TEXT_TRANSFORM_SOURCE})
target_link_libraries(gles-load-order PRIVATE Catch2::Catch2 krkr2core
    ${_KRKR2PLUGIN_LINK_ITEM})
catch_discover_tests(gles-load-order)

# Exercise static registration and unload without sharing the other plugin tests' TJS world.
add_executable(psdfile-contract main.cpp psdfile.cpp
    ${_ENGINE_API_TEXT_TRANSFORM_SOURCE})
target_link_libraries(psdfile-contract PRIVATE Catch2::Catch2 krkr2core
    ${_KRKR2PLUGIN_LINK_ITEM} psdparse)
catch_discover_tests(psdfile-contract)

add_executable(layer-pointer-gesture main.cpp layer-pointer-gesture.cpp
    ${_ENGINE_API_TEXT_TRANSFORM_SOURCE})
target_link_libraries(layer-pointer-gesture PRIVATE Catch2::Catch2 krkr2core
    ${_KRKR2PLUGIN_LINK_ITEM})
catch_discover_tests(layer-pointer-gesture)

add_executable(layer-image-assignment main.cpp layer-image-assignment.cpp
    ${_ENGINE_API_TEXT_TRANSFORM_SOURCE})
target_link_libraries(layer-image-assignment PRIVATE Catch2::Catch2 krkr2core
    ${_KRKR2PLUGIN_LINK_ITEM})
catch_discover_tests(layer-image-assignment)

add_executable(layer-accessibility-tree main.cpp layer-accessibility-tree.cpp
    ${_ENGINE_API_TEXT_TRANSFORM_SOURCE})
target_link_libraries(layer-accessibility-tree PRIVATE Catch2::Catch2 krkr2core
    ${_KRKR2PLUGIN_LINK_ITEM})
 target_include_directories(layer-accessibility-tree PRIVATE
    "${KRKR2_TESTS_ROOT}/core/visual"
    "${KRKR2_TESTS_ROOT}/core/visual/impl")
catch_discover_tests(layer-accessibility-tree)

add_executable(host-window-input main.cpp host-window-input.cpp
    ${_ENGINE_API_TEXT_TRANSFORM_SOURCE})
target_link_libraries(host-window-input PRIVATE Catch2::Catch2 krkr2core
    ${_KRKR2PLUGIN_LINK_ITEM})
catch_discover_tests(host-window-input)

if(UNIX AND NOT EMSCRIPTEN)
    find_package(Threads REQUIRED)
    if(NOT ANDROID)
        # TLS addresses can be hoisted across coroutine switches only in
        # optimized builds. Exercise the native loop even under Debug CI.
        add_executable(host-script-handoff host-script-handoff.cpp
            "${KRKR2_TESTS_ROOT}/core/environ/HostScriptLoop.cpp")
        target_compile_features(host-script-handoff PRIVATE cxx_std_17)
        target_compile_options(host-script-handoff PRIVATE -O3)
        target_include_directories(host-script-handoff PRIVATE
            "${KRKR2_TESTS_ROOT}/core/environ")
        target_link_libraries(host-script-handoff PRIVATE Threads::Threads)
        add_test(NAME host-script-handoff COMMAND host-script-handoff)
        set_tests_properties(host-script-handoff PROPERTIES TIMEOUT 20)
    endif()

    # Exercise the Android and Web script loop independently of the desktop
    # engine's coroutine backend.
    add_executable(threaded-script-loop threaded-script-loop.cpp
        "${KRKR2_TESTS_ROOT}/core/environ/HostScriptLoop.cpp"
        "${KRKR2_TESTS_ROOT}/core/visual/godot/GodotGpuBridge.cpp")
    target_compile_features(threaded-script-loop PRIVATE cxx_std_17)
    target_compile_definitions(threaded-script-loop PRIVATE KRKR_USE_PTHREAD_SCRIPT_LOOP)
    target_include_directories(threaded-script-loop PRIVATE
        "${KRKR2_TESTS_ROOT}/core/environ"
        "${KRKR2_ENGINE_ABI_INCLUDE_DIR}")
    target_link_libraries(threaded-script-loop PRIVATE Threads::Threads)
    add_test(NAME threaded-script-loop COMMAND threaded-script-loop)
    set_tests_properties(threaded-script-loop PROPERTIES TIMEOUT 20)
endif()

# Exercise the script callback contract without fonts, a window, or GPU state.
add_executable(textrender-edge-shadow main.cpp textrender-edge-shadow.cpp
    ${_ENGINE_API_TEXT_TRANSFORM_SOURCE})
target_link_libraries(textrender-edge-shadow PRIVATE Catch2::Catch2 krkr2core
    ${_KRKR2PLUGIN_LINK_ITEM})
catch_discover_tests(textrender-edge-shadow)
