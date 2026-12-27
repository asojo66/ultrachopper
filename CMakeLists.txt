cmake_minimum_required(VERSION 3.22)

set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal binary")

project(UltraChopper VERSION 1.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

if(MSVC)
    # Link the C++ runtime statically, so users do not need to install the redistributable.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/MP) # Compile the files of a target in parallel.
endif()

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 9.0.7
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(UltraChopper
    PRODUCT_NAME "UltraChopper"
    COMPANY_NAME "UltraChopper"
    BUNDLE_ID "com.ultrachopper.ultrachopper"
    PLUGIN_MANUFACTURER_CODE Uchp   # Never change these two codes once projects have been saved
    PLUGIN_CODE Ucp1                # with the plugin: hosts use them to find it again.
    FORMATS VST3 AU Standalone      # AU is only built on macOS.
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    VST3_CATEGORIES Instrument Sampler
    AU_MAIN_TYPE kAudioUnitType_MusicDevice)

target_sources(UltraChopper PRIVATE
    src/Parameters.cpp
    src/PluginProcessor.cpp
    src/PluginEditor.cpp
    src/WaveformView.cpp
    src/Decor.cpp
    src/Theme.cpp)

target_include_directories(UltraChopper PUBLIC src)

juce_add_binary_data(UltraChopperAssets SOURCES
    assets/fonts/BarlowCondensed-SemiBold.ttf
    # Rendered by tools/ArtRenderer.cpp
    assets/art/backdrop.jpg
    assets/art/wheel.png
    assets/art/spokes.png
    assets/art/hub.png
    assets/art/chain.png
    assets/art/plug.png
    assets/art/button.png
    assets/art/field.png
    assets/art/lampOff.png
    assets/art/lampOn.png)
set_target_properties(UltraChopperAssets PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_compile_definitions(UltraChopper PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(UltraChopper
    PRIVATE
        UltraChopperAssets
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

option(ULTRACHOPPER_BUILD_TESTS "Build the test programs" ON)

if(ULTRACHOPPER_BUILD_TESTS)
    enable_testing()

    # The sound engine on its own, without JUCE.
    add_executable(EngineTests tests/EngineTests.cpp)
    target_include_directories(EngineTests PRIVATE src)
    target_link_libraries(EngineTests PRIVATE juce::juce_recommended_warning_flags)

    foreach(group pitch manual bend glide notes sound sync grid abuse) # Separate, so that "ctest -j" runs them in parallel.
        add_test(NAME Engine.${group} COMMAND EngineTests ${group})
    endforeach()

    # The whole plugin: MIDI, saved state, sample loading and editor.
    # Reuses the JUCE modules that are already compiled into the plugin.
    add_executable(PluginTests tests/PluginTests.cpp)
    target_include_directories(PluginTests PRIVATE $<TARGET_PROPERTY:UltraChopper,INCLUDE_DIRECTORIES>)
    target_compile_definitions(PluginTests PRIVATE $<TARGET_PROPERTY:UltraChopper,COMPILE_DEFINITIONS>)
    target_link_libraries(PluginTests PRIVATE UltraChopper)
    add_test(NAME PluginTests COMMAND PluginTests)
endif()

option(ULTRACHOPPER_BUILD_ART_RENDERER "Build the program that renders assets/art" OFF)

if(ULTRACHOPPER_BUILD_ART_RENDERER)
    juce_add_binary_data(ArtRendererAssets NAMESPACE ArtRendererData HEADER_NAME ArtRendererData.h
        SOURCES assets/fonts/NewRocker-Regular.ttf)
    juce_add_console_app(ArtRenderer)
    target_sources(ArtRenderer PRIVATE tools/ArtRenderer.cpp)
    target_include_directories(ArtRenderer PRIVATE src)
    target_compile_definitions(ArtRenderer PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(ArtRenderer PRIVATE ArtRendererAssets juce::juce_gui_basics juce::juce_recommended_config_flags)
endif()
