cmake_minimum_required(VERSION 3.22)
project(ReelRec VERSION 0.5.0)
set(CMAKE_CXX_STANDARD 17)

include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.13 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(ReelRec
    COMPANY_NAME "COTERIA"
    PLUGIN_MANUFACTURER_CODE Cotr
    PLUGIN_CODE Rr01
    FORMATS VST3
    PRODUCT_NAME "ReelRec")

juce_add_binary_data(ReelRecAssets SOURCES assets/themes.zip)

target_sources(ReelRec PRIVATE Source/Plugin.cpp Source/Recorder.cpp Source/WinCapture.cpp)
target_compile_definitions(ReelRec PUBLIC JUCE_USE_CAMERA=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_compile_options(ReelRec PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
target_link_libraries(ReelRec
    PRIVATE ReelRecAssets juce::juce_audio_utils juce::juce_audio_devices juce::juce_video mfplat mfreadwrite mfuuid
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags)
