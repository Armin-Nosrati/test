cmake_minimum_required(VERSION 3.22)
project(RefMatch VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static runtime: no Visual C++ Redistributable needed on the user's PC
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(REFMATCH_BUILD_TESTS "Build headless unit tests" OFF)
option(REFMATCH_BUILD_PLUGIN "Build the VST3 plugin" ON)
set(JUCE_TAG "8.0.6" CACHE STRING "JUCE version to download")
set(JUCE_LOCAL_PATH "" CACHE PATH "Use a local JUCE checkout instead of downloading")

if(JUCE_LOCAL_PATH)
  add_subdirectory(${JUCE_LOCAL_PATH} JUCE EXCLUDE_FROM_ALL)
else()
  include(FetchContent)
  FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG ${JUCE_TAG}
    GIT_SHALLOW ON)
  FetchContent_MakeAvailable(JUCE)
endif()

set(REFMATCH_CORE_SOURCES
  Source/ReferenceLibrary.cpp
  Source/LiveAnalyzer.cpp)

set(REFMATCH_DEFS
  JUCE_WEB_BROWSER=0
  JUCE_USE_CURL=0
  JUCE_USE_MP3AUDIOFORMAT=1
  JUCE_DISPLAY_SPLASH_SCREEN=0
  JUCE_REPORT_APP_USAGE=0
  JUCE_STRICT_REFCOUNTEDPOINTER=1)

if(REFMATCH_BUILD_PLUGIN)
  juce_add_plugin(RefMatch
    COMPANY_NAME "RefMatch"
    PLUGIN_MANUFACTURER_CODE Rmch
    PLUGIN_CODE Rfm1
    FORMATS VST3
    PRODUCT_NAME "RefMatch"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    VST3_CATEGORIES Fx Analyzer
    COPY_PLUGIN_AFTER_BUILD FALSE)

  target_sources(RefMatch PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    ${REFMATCH_CORE_SOURCES})

  target_compile_definitions(RefMatch PUBLIC ${REFMATCH_DEFS} JUCE_VST3_CAN_REPLACE_VST2=0)

  target_link_libraries(RefMatch
    PRIVATE
      juce::juce_audio_processors
      juce::juce_audio_formats
      juce::juce_dsp
      juce::juce_gui_basics
      juce::juce_data_structures
    PUBLIC
      juce::juce_recommended_config_flags
      juce::juce_recommended_lto_flags
      juce::juce_recommended_warning_flags)
endif()

if(REFMATCH_BUILD_TESTS)
  juce_add_console_app(RefMatchTests PRODUCT_NAME "RefMatchTests")
  target_sources(RefMatchTests PRIVATE Tests/Tests.cpp ${REFMATCH_CORE_SOURCES})
  target_compile_definitions(RefMatchTests PRIVATE ${REFMATCH_DEFS} JUCE_USE_CURL=0)
  target_link_libraries(RefMatchTests PRIVATE
    juce::juce_audio_formats juce::juce_dsp juce::juce_data_structures juce::juce_events
    juce::juce_recommended_config_flags)
endif()
