cmake_minimum_required(VERSION 3.22)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
project(ReelRack VERSION 0.1.0)
set(CMAKE_CXX_STANDARD 17)

include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

set(FORMATS VST3)
if(APPLE)
    list(APPEND FORMATS AU)
endif()

juce_add_plugin(ReelRack
    COMPANY_NAME "ReelRack"
    PLUGIN_MANUFACTURER_CODE Rrck
    PLUGIN_CODE Rr01
    FORMATS ${FORMATS}
    PRODUCT_NAME "ReelRack")

juce_generate_juce_header(ReelRack)
target_sources(ReelRack PRIVATE Source/Plugin.cpp)
target_compile_definitions(ReelRack PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(ReelRack
    PRIVATE juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags)
