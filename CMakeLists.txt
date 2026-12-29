cmake_minimum_required(VERSION 3.22)
project(TrazoFX VERSION 0.1.0)
set(CMAKE_CXX_STANDARD 17)
include(FetchContent)
FetchContent_Declare(juce GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(juce)
juce_add_plugin(TrazoFX
  PLUGIN_MANUFACTURER_CODE Trzo PLUGIN_CODE Tfx1
  FORMATS VST3 Standalone PRODUCT_NAME "TrazoFX")
target_sources(TrazoFX PRIVATE Source/Plugin.cpp)
target_compile_definitions(TrazoFX PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(TrazoFX PRIVATE juce::juce_audio_utils PUBLIC juce::juce_recommended_config_flags)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
