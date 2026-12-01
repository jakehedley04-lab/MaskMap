# MaskMap - mixing assistant plugin (Windows VST3)
cmake_minimum_required(VERSION 3.22)

# Link the C++ runtime statically (/MT) so the plugin works on a fresh Windows
# machine without installing the Visual C++ Redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(MaskMap VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(MASKMAP_BUILD_TESTS     "Build the MaskMap unit tests"                         ON)
option(MASKMAP_DEBUG_READOUT   "Show the hidden CPU/debug readout (never in releases)" OFF)

# ---- JUCE (downloaded automatically, pinned to an exact version) -------------
include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.9
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(JUCE)

# ---- The plugin ---------------------------------------------------------------
juce_add_plugin(MaskMap
    COMPANY_NAME              "MaskMap"
    PRODUCT_NAME              "MaskMap"
    PLUGIN_MANUFACTURER_CODE  Mskm
    PLUGIN_CODE               Mkmp
    FORMATS                   VST3
    IS_SYNTH                  FALSE
    NEEDS_MIDI_INPUT          FALSE
    NEEDS_MIDI_OUTPUT         FALSE
    IS_MIDI_EFFECT            FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES           Fx Analyzer EQ
    # Never copy into Program Files automatically (that needs admin rights).
    COPY_PLUGIN_AFTER_BUILD   FALSE)

file(GLOB_RECURSE MASKMAP_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Source/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Source/*.h")
target_sources(MaskMap PRIVATE ${MASKMAP_SOURCES})

target_compile_definitions(MaskMap
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
        JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_USE_FLAC=1
        MASKMAP_DEBUG_READOUT=$<BOOL:${MASKMAP_DEBUG_READOUT}>)

target_link_libraries(MaskMap
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Put the finished plugin in one obvious place: <build folder>/output/MaskMap.vst3
set(MASKMAP_OUTPUT_DIR "${CMAKE_BINARY_DIR}/output")
get_target_property(MASKMAP_VST3_BUNDLE MaskMap_VST3 JUCE_PLUGIN_ARTEFACT_FILE)
add_custom_command(TARGET MaskMap_VST3 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E remove_directory "${MASKMAP_OUTPUT_DIR}/MaskMap.vst3"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${MASKMAP_VST3_BUNDLE}" "${MASKMAP_OUTPUT_DIR}/MaskMap.vst3"
    COMMENT "Copying MaskMap.vst3 to ${MASKMAP_OUTPUT_DIR}")

# ---- Unit tests ---------------------------------------------------------------
if (MASKMAP_BUILD_TESTS)
    juce_add_console_app(MaskMapTests PRODUCT_NAME "MaskMapTests")
    target_sources(MaskMapTests PRIVATE Tests/TestMain.cpp ${MASKMAP_SOURCES})
    target_include_directories(MaskMapTests PRIVATE Source)
    target_compile_definitions(MaskMapTests PRIVATE
        JucePlugin_Name="MaskMap"
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_USE_FLAC=1
        MASKMAP_DEBUG_READOUT=1)
    target_link_libraries(MaskMapTests PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)
endif()
