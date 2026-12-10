cmake_minimum_required(VERSION 3.20)
project(cashout_engine VERSION 2.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# VST3 hosting doubles the build time, because it drags in the Steinberg SDK
# and that is not a small library. The engine's core - device, mixer,
# transport, capture - does not need it, so it stays a switch: you can get a
# working engine in twenty seconds while iterating, and turn plugins back on
# when you need them.
option(CASHOUT_ENGINE_VST3 "Host VST3 plugins live in the signal path" ON)

add_library(cashout_audio STATIC
    src/mixer.cpp
    src/sequencer.cpp
    src/instrument.cpp
    src/effects.cpp
    src/midi_input.cpp
    src/input_capture.h
    src/wav.cpp
    src/dsp.cpp
)
target_include_directories(cashout_audio PUBLIC src)
# WinMM is the native MIDI device API; nothing else in the DAW depends on it.
if(WIN32)
    target_link_libraries(cashout_audio PUBLIC winmm)
endif()

add_executable(cashout_engine
    src/main.cpp
    src/device.cpp
    src/input_device.cpp
    src/mastering.cpp
    src/json.cpp
)

# The FL Studio project reader is reused source from LYNX-SHARE
# (third_party/lynx_flp, AGPL-3.0, unmodified). It is C++20 because its public
# header uses std::span; keeping it in its own library lets the engine itself
# stay C++17 and see only the plain C API in src/flp_import.h.
add_library(cashout_flp STATIC
    third_party/lynx_flp/flp/Flp.cpp
    third_party/lynx_flp/flp/FlpWrite.cpp
    src/flp_import.cpp
)
set_target_properties(cashout_flp PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_include_directories(cashout_flp PUBLIC third_party/lynx_flp)

target_link_libraries(cashout_engine PRIVATE cashout_audio cashout_flp)

# Test-only fixture generator (writes a real .flp through the reused writer).
# Never installed: the installer ships the engine executable only.
add_executable(flp_fixture tests/flp_fixture.cpp)
set_target_properties(flp_fixture PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_link_libraries(flp_fixture PRIVATE cashout_flp)

# Native engine tests: the mixer and sequencer without a device.
add_executable(engine_tests tests/engine_tests.cpp)
target_link_libraries(engine_tests PRIVATE cashout_audio)

# Repeatable benchmark: same code path, fixed project, printed timings.
add_executable(engine_bench tests/engine_bench.cpp)
target_link_libraries(engine_bench PRIVATE cashout_audio)

target_include_directories(cashout_engine PRIVATE src)

# avrt is MMCSS - the Pro Audio scheduling class. Without it the render
# thread is an ordinary thread and Windows will deschedule it under UI load,
# which is exactly when a DAW must not glitch.
target_link_libraries(cashout_engine PRIVATE avrt ole32 ws2_32)

# MinGW keeps KSDATAFORMAT_SUBTYPE_PCM / _IEEE_FLOAT (from ksmedia.h) in
# libksguid; MSVC resolves them from its own UUID libraries. Without this the
# device code compiles and then fails to link on a clang/mingw build.
if(NOT MSVC)
    target_link_libraries(cashout_engine PRIVATE ksguid)
endif()

if(MSVC)
    target_compile_options(cashout_engine PRIVATE /W4 /EHsc /fp:fast)
    target_compile_definitions(cashout_engine PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
    # Release builds get the vectoriser; the mixer's inner loops are exactly
    # the shape it handles well.
    target_compile_options(cashout_engine PRIVATE $<$<CONFIG:Release>:/O2>)
endif()

if(CASHOUT_ENGINE_VST3)
    set(VST3_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../external/vst3sdk" CACHE PATH "VST3 SDK root")
    if(NOT EXISTS "${VST3_SDK_DIR}/CMakeLists.txt")
        message(FATAL_ERROR "VST3 SDK not found at ${VST3_SDK_DIR}. Clone steinbergmedia/vst3sdk there, or configure with -DCASHOUT_ENGINE_VST3=OFF.")
    endif()

    # Same trimming as the standalone host: none of the SDK's examples,
    # validators or GUI stack are wanted, and every one of them is build
    # time plus another way for the build to break.
    set(SMTG_ENABLE_VSTGUI_SUPPORT OFF CACHE BOOL "" FORCE)
    set(SMTG_ENABLE_VST3_PLUGIN_EXAMPLES OFF CACHE BOOL "" FORCE)
    # The ABI experiment builds Cashout's own minimal test plugin
    # (engine/tests/mini_plugin.cpp), not the SDK samples, so it does not need
    # VSTGUI or the examples:
    #   cmake ... -DCASHOUT_BUILD_VST3_TEST_PLUGIN=ON
    #   cmake --build ... --target cashout_mini_test
    option(CASHOUT_BUILD_VST3_TEST_PLUGIN "Build the minimal VST3 test plugin" OFF)
    set(SMTG_ENABLE_VST3_HOSTING_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SMTG_CREATE_PLUGIN_LINK OFF CACHE BOOL "" FORCE)
    set(SMTG_RUN_VST_VALIDATOR OFF CACHE BOOL "" FORCE)

    add_subdirectory("${VST3_SDK_DIR}" vst3sdk EXCLUDE_FROM_ALL)

    if(CASHOUT_BUILD_VST3_TEST_PLUGIN)
        # The decisive host/plugin experiment: a plugin built with this same
        # toolchain. Test-only, never installed.
        smtg_add_vst3plugin(cashout_mini_test
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/mini_plugin.cpp"
            "${VST3_SDK_DIR}/public.sdk/source/main/dllmain.cpp"
            "${VST3_SDK_DIR}/public.sdk/source/vst/vstsinglecomponenteffect.cpp"
        )
        target_include_directories(cashout_mini_test PRIVATE "${VST3_SDK_DIR}")
        target_link_libraries(cashout_mini_test PRIVATE sdk base pluginterfaces)
    endif()

    target_sources(cashout_engine PRIVATE
        src/vst_insert.cpp
        src/vst_sandbox.cpp
        # module_win32.cpp is the platform half of Module::create and is not
        # part of sdk_hosting; without it the link fails on an unresolved
        # Module::create.
        "${VST3_SDK_DIR}/public.sdk/source/vst/hosting/module_win32.cpp"
        "${VST3_SDK_DIR}/public.sdk/source/common/memorystream.cpp"
        "${VST3_SDK_DIR}/public.sdk/source/vst/hosting/plugprovider.cpp"
        "${VST3_SDK_DIR}/public.sdk/source/vst/hosting/parameterchanges.cpp"
        # IEventList for live MIDI input to hosted plugins.
        "${VST3_SDK_DIR}/public.sdk/source/vst/hosting/eventlist.cpp"
    )
    target_include_directories(cashout_engine PRIVATE "${VST3_SDK_DIR}")
    target_link_libraries(cashout_engine PRIVATE sdk_hosting base pluginterfaces shlwapi)
    target_compile_definitions(cashout_engine PRIVATE CASHOUT_ENGINE_VST3=1)
    # __try/__except guards plugin code; SEH is a Microsoft extension even on
    # the MinGW target, and only clang implements it there.
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(cashout_engine PRIVATE -fms-extensions)
    endif()
else()
    target_compile_definitions(cashout_engine PRIVATE CASHOUT_ENGINE_VST3=0)
endif()
