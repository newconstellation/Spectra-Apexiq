cmake_minimum_required(VERSION 3.22)

# Must come before project(), which otherwise fixes it to the build Mac's own version.
set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")

project(SPECTRA_APEXIQ VERSION 0.0.7 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Option names keep the SH_ prefix shared by the SPECTRA plugins, so the same
# build commands work in every repository.
option(SH_BUILD_TESTS "Build the unit tests" ON)
option(SH_BUILD_PLUGIN "Build the JUCE plugin (needs JUCE)" ON)
option(SH_COPY_PLUGIN "Copy the built plugin into the user plug-in folders" OFF)

# DSP core: plain C++, no JUCE, unit tested on its own. Headers, plus the
# saturator curves (shared with TRANSMORPHIQ) compiled once here.
add_library(apx_dsp STATIC source/dsp/AnalogSaturator.cpp)
target_include_directories(apx_dsp PUBLIC source)
target_compile_features(apx_dsp PUBLIC cxx_std_20)
set_target_properties(apx_dsp PROPERTIES POSITION_INDEPENDENT_CODE ON)

set(APX_WARNINGS -Wall -Wextra -Wpedantic -Wshadow)
if(MSVC)
    set(APX_WARNINGS /W4)
endif()
target_compile_options(apx_dsp PRIVATE ${APX_WARNINGS})

include(FetchContent)

if(SH_BUILD_PLUGIN)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.18-security
        GIT_SHALLOW ON)
    FetchContent_MakeAvailable(JUCE)

    if(APPLE)
        set(SH_FORMATS AU VST3 Standalone)
    else()
        set(SH_FORMATS VST3 Standalone)
    endif()

    juce_add_plugin(SpectraApexiq
        COMPANY_NAME "SPECTRA"
        BUNDLE_ID "com.spectra.apexiq"
        PLUGIN_MANUFACTURER_CODE Sptr
        PLUGIN_CODE Apx1
        PRODUCT_NAME "SPECTRA APEXIQ"
        PLUGIN_NAME "SPECTRA APEXIQ"
        DESCRIPTION "Three-Stage Mastering Limiter"
        FORMATS ${SH_FORMATS}
        IS_SYNTH FALSE
        NEEDS_MIDI_INPUT FALSE
        NEEDS_MIDI_OUTPUT FALSE
        IS_MIDI_EFFECT FALSE
        AU_MAIN_TYPE kAudioUnitType_Effect
        VST3_CATEGORIES Fx Dynamics Mastering
        COPY_PLUGIN_AFTER_BUILD ${SH_COPY_PLUGIN})

    target_sources(SpectraApexiq PRIVATE
        source/PluginProcessor.cpp
        source/PluginEditor.cpp
        source/Parameters.cpp
        source/ui/Theme.cpp
        source/ui/Controls.cpp
        source/ui/LoudnessRadar.cpp)

    # Embedded fonts (SIL Open Font License, see resources/fonts).
    juce_add_binary_data(apx_assets SOURCES
        resources/fonts/Michroma-Regular.ttf
        resources/fonts/BarlowSemiCondensed-SemiBold.ttf
        resources/fonts/BarlowSemiCondensed-Bold.ttf
        resources/fonts/IBMPlexMono-Regular.ttf
        resources/fonts/IBMPlexMono-Medium.ttf)
    set_target_properties(apx_assets PROPERTIES POSITION_INDEPENDENT_CODE ON)

    target_compile_definitions(SpectraApexiq PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0)

    target_link_libraries(SpectraApexiq
        PRIVATE
            apx_dsp
            apx_assets
            juce::juce_audio_utils
            juce::juce_dsp
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)
endif()

if(SH_BUILD_TESTS)
    FetchContent_Declare(googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG v1.15.2
        GIT_SHALLOW ON)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)

    enable_testing()
    add_executable(apx_dsp_tests
        tests/LimiterTests.cpp
        tests/LoudnessTests.cpp
        tests/BypassSwitchTests.cpp
        tests/LatencyDelayTests.cpp
        tests/AnalogSaturatorTests.cpp
        tests/BandSaturatorTests.cpp)
    target_link_libraries(apx_dsp_tests PRIVATE apx_dsp GTest::gtest_main)
    target_compile_options(apx_dsp_tests PRIVATE ${APX_WARNINGS})
    include(GoogleTest)
    # PRE_TEST: list the tests when ctest runs, not at link time (Xcode signs
    # test programs after linking, and macOS kills unsigned arm64 binaries).
    gtest_discover_tests(apx_dsp_tests DISCOVERY_MODE PRE_TEST)

    if(SH_BUILD_PLUGIN)
        add_executable(apx_plugin_tests tests/ProcessorTests.cpp)
        target_link_libraries(apx_plugin_tests PRIVATE SpectraApexiq apx_dsp juce::juce_audio_utils juce::juce_dsp GTest::gtest_main)
        target_include_directories(apx_plugin_tests PRIVATE source)
        gtest_discover_tests(apx_plugin_tests DISCOVERY_TIMEOUT 60 DISCOVERY_MODE PRE_TEST)

        # Offline render and measurement tool (not run by ctest).
        add_executable(apx_render tests/Render.cpp)
        target_link_libraries(apx_render PRIVATE SpectraApexiq apx_dsp juce::juce_audio_utils juce::juce_dsp)
        target_include_directories(apx_render PRIVATE source)
    endif()
endif()
