cmake_minimum_required(VERSION 3.22)

# macOS: one universal plugin for Apple Silicon and Intel (must be set before project())
if(APPLE)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
endif()

project(ReelRec VERSION 0.7.4)
set(CMAKE_CXX_STANDARD 17)
if(APPLE)
    enable_language(OBJCXX)
endif()

include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.13 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(ReelRec
    COMPANY_NAME "COTERIA"
    PLUGIN_MANUFACTURER_CODE Cotr
    PLUGIN_CODE Rr01
    FORMATS VST3
    PRODUCT_NAME "ReelRec"
    BUNDLE_ID com.coteria.reelrec)

juce_add_binary_data(ReelRecAssets SOURCES assets/themes.zip)

target_sources(ReelRec PRIVATE Source/Plugin.cpp Source/Recorder.cpp)
target_compile_definitions(ReelRec PUBLIC JUCE_USE_CAMERA=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_compile_options(ReelRec PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
target_link_libraries(ReelRec
    PRIVATE ReelRecAssets juce::juce_audio_utils juce::juce_audio_devices juce::juce_video
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags)

if(WIN32)
    # screen: GDI, video files: Media Foundation
    target_sources(ReelRec PRIVATE Source/WinCapture.cpp)
    target_link_libraries(ReelRec PRIVATE mfplat mfreadwrite mfuuid)
elseif(APPLE)
    # screen: CoreGraphics, video files: AVFoundation
    target_sources(ReelRec PRIVATE Source/MacCapture.mm)
    set_source_files_properties(Source/MacCapture.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_link_libraries(ReelRec PRIVATE
        "-framework Cocoa" "-framework AVFoundation" "-framework CoreMedia"
        "-framework CoreVideo" "-framework CoreGraphics" "-framework ApplicationServices")
endif()
