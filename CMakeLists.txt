cmake_minimum_required(VERSION 3.22)
project(SD-Blast VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

enable_testing()

include(FetchContent)
# Local build reuse: if the JUCE checkout from the SD-Duck build is present,
# use it instead of cloning again. (Local-only project: no CI, no release.)
if(EXISTS "$ENV{HOME}/workspace/_tmp/sd-plugins/sd-duck/build/_deps/juce-src/CMakeLists.txt")
    set(FETCHCONTENT_SOURCE_DIR_JUCE "$ENV{HOME}/workspace/_tmp/sd-plugins/sd-duck/build/_deps/juce-src")
endif()
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.6
)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(SD-Blast
    COMPANY_NAME "SD-Audio"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD TRUE
    PLUGIN_MANUFACTURER_CODE SgDr
    PLUGIN_CODE SdBl
    FORMATS VST3
    PRODUCT_NAME "SD-Blast"
)

juce_add_binary_data(SDBlast_Assets
    SOURCES
        Resources/Fonts/EncodeSansExpanded-Black.ttf
        Resources/Fonts/ChakraPetch-SemiBold.ttf
)

target_sources(SD-Blast PRIVATE
    Source/PluginProcessor.h
    Source/PluginProcessor.cpp
    Source/PluginEditor.h
    Source/PluginEditor.cpp
    Source/BlastEngine.h
    Source/ui/RetroLookAndFeel.h
    Source/ui/BlastVisualizer.h
)

target_compile_definitions(SD-Blast PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
)

if (MSVC)
    target_compile_options(SD-Blast PRIVATE /utf-8)
endif()

target_link_libraries(SD-Blast PRIVATE
    SDBlast_Assets
    juce::juce_audio_utils
    juce::juce_audio_processors
    juce::juce_dsp
    juce::juce_gui_basics
    juce::juce_gui_extra
)

# ------------------------------------------------------------------------------
# DSP engine test (plain C++ executable, no JUCE dependency)
# ------------------------------------------------------------------------------
add_executable(BlastEngineTest Tests/BlastEngineTest.cpp)
target_include_directories(BlastEngineTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)
target_compile_features(BlastEngineTest PRIVATE cxx_std_20)
if(MSVC)
    target_compile_options(BlastEngineTest PRIVATE /W4)
else()
    target_compile_options(BlastEngineTest PRIVATE -Wall -Wextra)
endif()
add_test(NAME BlastEngineTest COMMAND BlastEngineTest)

# ------------------------------------------------------------------------------
# Processor Test (full SDBlastAudioProcessor end-to-end verification,
# same pattern as SD-Duck / SD-Verb)
# ------------------------------------------------------------------------------
juce_add_console_app(ProcessorTest PRODUCT_NAME "SDBlast_ProcessorTest")

target_sources(ProcessorTest PRIVATE
    Tests/ProcessorTest.cpp
    Source/PluginProcessor.cpp
    Source/PluginProcessor.h
    Source/PluginEditor.cpp
    Source/PluginEditor.h
    Source/ui/BlastVisualizer.h
)

target_include_directories(ProcessorTest PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

target_compile_definitions(ProcessorTest PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JucePlugin_Name="SD-Blast"
)

if (MSVC)
    target_compile_options(ProcessorTest PRIVATE /utf-8)
endif()

target_link_libraries(ProcessorTest
    PRIVATE
        SDBlast_Assets
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_dsp
        juce::juce_gui_basics
        juce::juce_gui_extra
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

add_test(NAME ProcessorTest COMMAND ProcessorTest)
