cmake_minimum_required(VERSION 3.22)

project(SliceCrate VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(APPLE)
    # Universal binary so it runs natively on Apple Silicon and Intel Macs
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "" FORCE)
endif()

# Use a local JUCE checkout if given (-DJUCE_DIR=/path/to/JUCE), otherwise download it.
set(JUCE_DIR "" CACHE PATH "Path to a local JUCE checkout (optional)")
if(JUCE_DIR)
    add_subdirectory(${JUCE_DIR} JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.10
        GIT_SHALLOW ON)
    FetchContent_MakeAvailable(JUCE)
endif()

# Copy plugins into the system plug-in folders after building (Mac: ~/Library). On Windows
# Common Files needs admin, so build-windows.bat does that copy instead.
if(WIN32)
    set(COPY_DEFAULT OFF)
else()
    set(COPY_DEFAULT ON)
endif()
option(SLICECRATE_COPY_PLUGIN "Copy plugin to the plug-in folder after build" ${COPY_DEFAULT})

juce_add_plugin(SliceCrate
    COMPANY_NAME "SliceCrate"
    BUNDLE_ID "com.slicecrate.plugin"
    PLUGIN_MANUFACTURER_CODE Slcr
    PLUGIN_CODE Scr1
    FORMATS VST3 AU Standalone
    PRODUCT_NAME "SliceCrate"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD ${SLICECRATE_COPY_PLUGIN}
    VST3_CATEGORIES Instrument Sampler
    AU_MAIN_TYPE kAudioUnitType_MusicDevice)

juce_add_binary_data(SliceCrateRecords
    NAMESPACE SliceCrateData
    SOURCES
        Resources/Records/records.json
        Resources/Records/record_01.ogg
        Resources/Records/record_02.ogg
        Resources/Records/record_03.ogg
        Resources/Records/record_04.ogg
        Resources/Records/record_05.ogg
        Resources/Records/record_06.ogg
        Resources/Records/break_01.ogg
        Resources/Records/break_02.ogg
        Resources/Records/break_03.ogg
        Resources/Records/break_04.ogg
        Resources/Records/break_05.ogg
        Resources/Records/break_06.ogg
        Resources/Fonts/Silkscreen-Regular.ttf
        Resources/Fonts/Silkscreen-Bold.ttf)

# Stem splitting (Demucs) is a Windows-only feature for now
if(WIN32)
    set(STEMS_DEFAULT ON)
else()
    set(STEMS_DEFAULT OFF)
endif()
option(SLICECRATE_ENABLE_STEMS "Enable the Demucs stem splitter" ${STEMS_DEFAULT})

target_sources(SliceCrate PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/Library.cpp
    Source/Chopper.cpp
    Source/StemSplitter.cpp)

target_compile_definitions(SliceCrate PUBLIC
    SLICECRATE_ENABLE_STEMS=$<BOOL:${SLICECRATE_ENABLE_STEMS}>
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_USE_OGGVORBIS=1
    JUCE_USE_FLAC=1
    JUCE_USE_MP3AUDIOFORMAT=1)

target_link_libraries(SliceCrate
    PRIVATE
        SliceCrateRecords
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

option(SLICECRATE_TESTS "Build the headless test runner" OFF)
if(SLICECRATE_TESTS)
    juce_add_console_app(SliceCrateTests PRODUCT_NAME "SliceCrateTests")
    target_sources(SliceCrateTests PRIVATE
        Tests/Tests.cpp Source/PluginProcessor.cpp Source/PluginEditor.cpp Source/Library.cpp Source/Chopper.cpp Source/StemSplitter.cpp)
    target_compile_definitions(SliceCrateTests PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_OGGVORBIS=1 JUCE_USE_FLAC=1 JUCE_USE_MP3AUDIOFORMAT=1
        JucePlugin_Name="SliceCrate" JUCE_MODAL_LOOPS_PERMITTED=1
        SLICECRATE_ENABLE_STEMS=$<BOOL:${SLICECRATE_ENABLE_STEMS}>)
    target_link_libraries(SliceCrateTests PRIVATE SliceCrateRecords juce::juce_audio_utils juce::juce_dsp
        PUBLIC juce::juce_recommended_config_flags)
endif()
if(SLICECRATE_TESTS)
    juce_add_console_app(SliceCratePaintBench PRODUCT_NAME "SliceCratePaintBench")
    target_sources(SliceCratePaintBench PRIVATE
        Tests/PaintBench.cpp Source/PluginProcessor.cpp Source/PluginEditor.cpp Source/Library.cpp Source/Chopper.cpp Source/StemSplitter.cpp)
    target_compile_definitions(SliceCratePaintBench PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_OGGVORBIS=1 JUCE_USE_FLAC=1 JUCE_USE_MP3AUDIOFORMAT=1
        JucePlugin_Name="SliceCrate" JUCE_MODAL_LOOPS_PERMITTED=1 SLICECRATE_ENABLE_STEMS=1)
    target_link_libraries(SliceCratePaintBench PRIVATE SliceCrateRecords juce::juce_audio_utils juce::juce_dsp
        PUBLIC juce::juce_recommended_config_flags)
endif()
