cmake_minimum_required(VERSION 3.22)
project(StringBox VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
                     GIT_TAG 8.0.10 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)
juce_add_plugin(StringBox
    PRODUCT_NAME "StringBox"
    PLUGIN_MANUFACTURER_CODE Home
    PLUGIN_CODE Stbx
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    FORMATS VST3 Standalone)
target_sources(StringBox PRIVATE Source/Plugin.cpp)
target_compile_definitions(StringBox PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(StringBox PRIVATE juce::juce_audio_utils
                      PUBLIC juce::juce_recommended_config_flags)
