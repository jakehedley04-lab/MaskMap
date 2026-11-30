cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal binary")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS version")
endif()

project(MaskMap VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(MASKMAP_BUILD_TESTS "Build the MaskMap unit-test console app" ON)

# JUCE: use external/JUCE if present, otherwise fetch JUCE 8.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/JUCE/CMakeLists.txt")
    add_subdirectory(external/JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.10
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

set(MASKMAP_FORMATS VST3)
if(APPLE)
    list(APPEND MASKMAP_FORMATS AU)
endif()

juce_add_plugin(MaskMap
    COMPANY_NAME "MaskMap"
    BUNDLE_ID "com.maskmap.maskmap"
    PLUGIN_MANUFACTURER_CODE Mskm
    PLUGIN_CODE Mkmp
    FORMATS ${MASKMAP_FORMATS}
    PRODUCT_NAME "MaskMap"
    DESCRIPTION "Reference check and masking map with per-track corrective EQ"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Analyzer EQ
    AU_MAIN_TYPE kAudioUnitType_Effect)

set(MASKMAP_CORE_SOURCES
    Source/Core/Bands.cpp
    Source/Core/Loudness.cpp
    Source/Core/BandAnalyser.cpp
    Source/Core/MixAnalyser.cpp
    Source/Core/Instruments.cpp
    Source/Core/Collision.cpp
    Source/Core/Phrases.cpp
    Source/Core/FixEngine.cpp
    Source/Eq/EqTypes.cpp
    Source/Eq/EqDesign.cpp
    Source/Eq/EqProcessor.cpp
    Source/Comms/Registry.cpp
    Source/Comms/SharedMemoryBridge.cpp
    Source/Main/MainEngine.cpp
    Source/Main/ReferenceLoader.cpp
    Source/Plugin/Parameters.cpp
    Source/Plugin/PluginProcessor.cpp)

set(MASKMAP_UI_SOURCES
    Source/UI/LookAndFeel.cpp
    Source/UI/EqDisplay.cpp
    Source/UI/SendView.cpp
    Source/UI/ReferenceTab.cpp
    Source/UI/Heatmap.cpp
    Source/UI/MaskMapTab.cpp
    Source/UI/MainView.cpp
    Source/Plugin/PluginEditor.cpp)

set(MASKMAP_JUCE_MODULES
    juce::juce_audio_utils
    juce::juce_audio_processors
    juce::juce_audio_formats
    juce::juce_dsp
    juce::juce_gui_extra)

set(MASKMAP_DEFINITIONS
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_USE_FLAC=1)

target_sources(MaskMap PRIVATE ${MASKMAP_CORE_SOURCES} ${MASKMAP_UI_SOURCES})
target_include_directories(MaskMap PRIVATE Source)
target_compile_definitions(MaskMap PUBLIC ${MASKMAP_DEFINITIONS})
target_link_libraries(MaskMap
    PRIVATE ${MASKMAP_JUCE_MODULES}
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags juce::juce_recommended_warning_flags)

if(MASKMAP_BUILD_TESTS)
    juce_add_console_app(MaskMapTests PRODUCT_NAME "MaskMapTests")
    target_sources(MaskMapTests PRIVATE
        ${MASKMAP_CORE_SOURCES}
        ${MASKMAP_UI_SOURCES}
        Tests/TestMain.cpp
        Tests/TestHelpers.cpp
        Tests/CoreTests.cpp
        Tests/EqTests.cpp
        Tests/PluginTests.cpp
        Tests/ScreenshotTests.cpp)
    target_include_directories(MaskMapTests PRIVATE Source Tests)
    target_compile_definitions(MaskMapTests PRIVATE
        ${MASKMAP_DEFINITIONS}
        MASKMAP_TESTS=1
        JUCE_MODAL_LOOPS_PERMITTED=1
        JucePlugin_Name="MaskMap"
        JucePlugin_Build_Standalone=0)
    target_link_libraries(MaskMapTests
        PRIVATE ${MASKMAP_JUCE_MODULES}
        juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
endif()
