cmake_minimum_required(VERSION 3.22)

# Static runtime on Windows: the plugin runs on any PC without installing
# the "Visual C++ Redistributable".
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(CrowdChoir VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.4
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(CrowdChoir
    COMPANY_NAME "CrowdAudio"
    PLUGIN_MANUFACTURER_CODE Crwd
    PLUGIN_CODE Chor
    FORMATS VST3
    PRODUCT_NAME "CrowdChoir"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Reverb)

target_sources(CrowdChoir PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginProcessor.h
    Source/CrowdEngine.h)

target_compile_definitions(CrowdChoir PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(CrowdChoir
    PRIVATE juce::juce_audio_utils
    PUBLIC  juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags)
