# Mic Leveler - automatic gain control for spoken word
# Copyright (C) 2026 the Mic Leveler authors
# SPDX-License-Identifier: AGPL-3.0-only

cmake_minimum_required(VERSION 3.22)

# Must be set before project(). Ignored on other platforms.
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

project(MIC_LEVELER VERSION 1.0.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Link the MSVC runtime statically so the plugin loads in any host
# without needing a matching Visual C++ redistributable. Ignored elsewhere.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# JUCE: use a local checkout in external/JUCE if there is one, otherwise download it.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/JUCE/CMakeLists.txt")
    add_subdirectory(external/JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 9.0.7 GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

#==============================================================================
# Plugin: VST3 + Standalone everywhere, plus Audio Unit on macOS
set(MICLEVELER_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND MICLEVELER_FORMATS AU)
endif()

juce_add_plugin(MicLeveler
    COMPANY_NAME "MicLeveler"
    PLUGIN_MANUFACTURER_CODE Mlev
    PLUGIN_CODE Mlv1
    FORMATS ${MICLEVELER_FORMATS}
    PRODUCT_NAME "Mic Leveler"
    DESCRIPTION "Automatic gain control (AGC) for spoken word"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Dynamics
    AU_MAIN_TYPE kAudioUnitType_Effect
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

target_sources(MicLeveler PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

target_compile_definitions(MicLeveler PUBLIC
    MIC_LEVELER_VERSION="${PROJECT_VERSION}"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    # The plugin reads no audio files or images: leave the codecs out of the binaries.
    JUCE_USE_FLAC=0
    JUCE_USE_OGGVORBIS=0
    JUCE_USE_OPUS=0
    JUCE_USE_MP3AUDIOFORMAT=0
    JUCE_USE_WINDOWS_MEDIA_FORMAT=0
    JUCE_USE_WEBP=0
    # Standalone on Linux: JACK / PipeWire besides ALSA (libjack is loaded at runtime if present)
    $<$<PLATFORM_ID:Linux>:JUCE_JACK=1>)

target_link_libraries(MicLeveler
    PRIVATE
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

#==============================================================================
# Test harness: synthetic self-test of the DSP, hosting of the built VST3 like a
# DAW, processing of your own recordings, and screenshots of the plugin window.
option(MICLEVELER_BUILD_TESTS "Build the command line test harness" ON)
if(MICLEVELER_BUILD_TESTS)
    juce_add_console_app(MicLevelerTest PRODUCT_NAME "MicLevelerTest")
    target_sources(MicLevelerTest PRIVATE
        tests/MicLevelerTest.cpp
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp)
    target_compile_definitions(MicLevelerTest PRIVATE
        MIC_LEVELER_VERSION="${PROJECT_VERSION}"
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_PLUGINHOST_VST3=1
        JUCE_MODAL_LOOPS_PERMITTED=1
        JUCE_USE_WINRT_MIDI=0)
    target_link_libraries(MicLevelerTest
        PRIVATE
            juce::juce_audio_utils
            juce::juce_audio_formats
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags)

    # Run with: ctest --test-dir build -C Release --output-on-failure
    enable_testing()
    add_test(NAME selftest
             COMMAND MicLevelerTest selftest "$<GENEX_EVAL:$<TARGET_PROPERTY:MicLeveler_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>")
endif()
