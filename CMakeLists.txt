cmake_minimum_required(VERSION 3.22)

# JUCE 9 compiles C sources and its CMakeLists refuses to configure unless C
# was already enabled by the parent project ("Add 'C' to your project's LANGUAGES.").
project(MySynth VERSION 0.1.0 LANGUAGES C CXX)

# Pinned JUCE commit f8f8864172464b9adf9eba6101e1f784838d1597, which is tag 9.0.0.
# The hash is the pin. A tag can move, and GIT_SHALLOW is not valid for a bare hash.
#
# NeoHelpers.h calls FontOptions::withStyleFlags. That method was added in
# a66ace082f65c0aba0f44c1adb936e9bbf4f00c4 (2026-05-21) and is absent from every
# 8.0.x tag through 8.0.15, so 8.0.10 does not compile this project. 9.0.0 is
# the oldest tag that contains it.
#
# Leave JUCE_PATH empty to fetch that commit. Pass -DJUCE_PATH=/path/to/JUCE to
# use a local checkout instead. A value already stored in CMakeCache.txt, including
# the old preset default C:/JUCE, is reused on the next configure and overrides
# the pin. CMake does not drop a cached -D value when this default changes, so
# the override prints a warning. Delete the build directory, or reconfigure with
# cmake --preset <name> --fresh, to return to the pin.
# CMakePresets.json does not set JUCE_PATH. Its Visual Studio 2026 preset
# requires CMake 4.2 or newer (the Visual Studio 18 2026 generator).
set(JUCE_PATH "" CACHE PATH "Local JUCE checkout. Empty fetches the pinned 9.0.0 commit.")

if (JUCE_PATH)
    message(WARNING
        "JUCE_PATH='${JUCE_PATH}' overrides the pinned JUCE 9.0.0 "
        "(f8f8864172464b9adf9eba6101e1f784838d1597). "
        "Delete the build directory or reconfigure with "
        "'cmake --preset <name> --fresh' to use the pin.")

    if (NOT EXISTS "${JUCE_PATH}/CMakeLists.txt")
        message(FATAL_ERROR
            "JUCE not found at '${JUCE_PATH}'. "
            "Set -DJUCE_PATH= to a JUCE checkout, or leave it empty to fetch the pinned 9.0.0 commit.")
    endif()

    message(STATUS "Using local JUCE checkout: ${JUCE_PATH}")
    add_subdirectory("${JUCE_PATH}" JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(
        JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        f8f8864172464b9adf9eba6101e1f784838d1597 # tag 9.0.0
    )
    message(STATUS "Fetching pinned JUCE 9.0.0 commit f8f8864172464b9adf9eba6101e1f784838d1597")
    FetchContent_MakeAvailable(JUCE)
endif()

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
