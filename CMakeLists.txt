cmake_minimum_required(VERSION 3.22)

project(MySynth VERSION 0.1.0)

# External JUCE checkout (override with -DJUCE_PATH=... or a CMake preset).
set(JUCE_PATH "C:/JUCE" CACHE PATH "Path to the JUCE framework")

if (NOT EXISTS "${JUCE_PATH}/CMakeLists.txt")
    message(FATAL_ERROR
        "JUCE not found at '${JUCE_PATH}'. "
        "Set -DJUCE_PATH= to your JUCE framework directory.")
endif()

add_subdirectory("${JUCE_PATH}" JUCE)

juce_add_plugin(MySynth
    COMPANY_NAME "MyAudio"
    BUNDLE_ID "com.myaudio.mysynth"
    PLUGIN_MANUFACTURER_CODE MyAu
    PLUGIN_CODE Sy01
    FORMATS VST3
    PRODUCT_NAME "TrapLogic"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE
)

target_sources(MySynth
    PRIVATE
        Source/PluginProcessor.cpp
        Source/PluginProcessor.h
        Source/PluginEditor.cpp
        Source/PluginEditor.h
        Source/UI/TrapLogicControls.cpp
        Source/UI/TrapLogicControls.h
        Source/UI/TrapLogicColours.h
        Source/UI/NeoHelpers.h
)

target_compile_definitions(MySynth
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
)

target_compile_features(MySynth PRIVATE cxx_std_17)

target_link_libraries(MySynth
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

# Offline numeric check for filter headroom and panic silence.
# EXCLUDE_FROM_ALL keeps it out of the default build, including the Visual Studio
# "Build Solution" target, so a check-only link failure cannot fail the VST3 build.
# Build it explicitly with: cmake --build <build> --target FilterLevelCheck
add_executable(FilterLevelCheck EXCLUDE_FROM_ALL tools/FilterLevelCheck.cpp)
target_link_libraries(FilterLevelCheck
    PRIVATE
        MySynth
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)
target_include_directories(FilterLevelCheck PRIVATE Source)
target_compile_features(FilterLevelCheck PRIVATE cxx_std_17)
