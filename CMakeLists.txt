cmake_minimum_required(VERSION 3.22)
project(FPS VERSION 0.2.0)

# Point this at your JUCE folder: the one that has "modules" and CMakeLists.txt inside it.
#   cmake -S . -B build -DJUCE_PATH="/path/to/JUCE" -DCMAKE_BUILD_TYPE=Release
set(JUCE_PATH "" CACHE PATH "JUCE folder (contains CMakeLists.txt and modules/)")
if(NOT EXISTS "${JUCE_PATH}/CMakeLists.txt")
    message(FATAL_ERROR "Set JUCE_PATH to your JUCE folder, e.g. -DJUCE_PATH=\"/Volumes/YourSSD/JUCE\"")
endif()
add_subdirectory("${JUCE_PATH}" JUCE)

juce_add_gui_app(FPS
    PRODUCT_NAME "FPS"
    COMPANY_NAME "Julian Currier"
    BUNDLE_ID "com.juliancurrier.fps"
    MICROPHONE_PERMISSION_ENABLED TRUE      # needed later for Input Monitor mode
    MICROPHONE_PERMISSION_TEXT "FPS listens to your audio interface inputs for live blind shootouts.")

juce_generate_juce_header(FPS)

target_sources(FPS PRIVATE
    Source/Main.cpp
    Source/MainComponent.cpp
    Source/MainComponent.h)

target_include_directories(FPS PRIVATE Source)

target_compile_definitions(FPS PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(FPS PRIVATE
    juce::juce_audio_utils
    juce::juce_audio_formats
    juce::juce_audio_devices
    juce::juce_gui_basics
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
