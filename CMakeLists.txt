cmake_minimum_required(VERSION 3.22)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
project(VertiCam VERSION 0.1.0)
set(CMAKE_CXX_STANDARD 17)

include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

set(FORMATS VST3)
if(APPLE)
    list(APPEND FORMATS AU)
endif()

juce_add_plugin(VertiCam
    COMPANY_NAME "VertiCam"
    PLUGIN_MANUFACTURER_CODE Vcam
    PLUGIN_CODE Vc01
    FORMATS ${FORMATS}
    PRODUCT_NAME "VertiCam")

juce_generate_juce_header(VertiCam)
target_sources(VertiCam PRIVATE Source/Plugin.cpp)
target_compile_definitions(VertiCam PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(VertiCam
    PRIVATE juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags)
