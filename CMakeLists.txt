cmake_minimum_required(VERSION 3.22)

project(INSPECTOR)

# The version comes from the newest git tag (like v0.1.0). A release build shows the tag,
# other builds show how far past it they are, like v0.1.0-2-gabc1234.
set(INSPECTOR_VERSION_TEXT "dev")
set(INSPECTOR_VERSION_NUMBER "0.0.0")
find_package(Git QUIET)

if(GIT_FOUND)
    execute_process(COMMAND "${GIT_EXECUTABLE}" describe --tags --match "v[0-9]*"
                    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                    OUTPUT_VARIABLE gitDescribe
                    OUTPUT_STRIP_TRAILING_WHITESPACE
                    ERROR_QUIET
                    RESULT_VARIABLE gitDescribeResult)

    if(gitDescribeResult EQUAL 0 AND gitDescribe MATCHES "^v([0-9]+[.][0-9]+[.][0-9]+)")
        set(INSPECTOR_VERSION_TEXT "${gitDescribe}")
        set(INSPECTOR_VERSION_NUMBER "${CMAKE_MATCH_1}")
    endif()
endif()

message(STATUS "Inspector version: ${INSPECTOR_VERSION_TEXT}")

# Put the Visual C++ runtime inside the plugin, so it works on PCs without the Visual C++ Redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_CXX_STANDARD 20)

add_subdirectory(libs/JUCE)

# Company name and manufacturer code are the same as in the user's other plugins, so DAWs list them all
# under "Kursat". Never change PLUGIN_CODE: DAWs use it to find the plugin in saved projects.
juce_add_plugin(Inspector
    VERSION ${INSPECTOR_VERSION_NUMBER}
    COMPANY_NAME "Kursat"
    PLUGIN_MANUFACTURER_CODE Kurs
    PLUGIN_CODE Insp
    FORMATS VST3 Standalone
    PRODUCT_NAME "Inspector"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(Inspector
    PRIVATE
        plugin/Source/Analysis.cpp
        plugin/Source/Chain.cpp
        plugin/Source/CustomAmp.cpp
        plugin/Source/LiveView.cpp
        plugin/Source/Measure.cpp
        plugin/Source/Model.cpp
        plugin/Source/MeasurePanel.cpp
        plugin/Source/NativeClip.cpp
        plugin/Source/Plot.cpp
        plugin/Source/PluginEditor.cpp
        plugin/Source/PluginProcessor.cpp
        plugin/Source/Report.cpp
        plugin/Source/ResultsView.cpp
        plugin/Source/SignalGenerator.cpp)

target_compile_definitions(Inspector
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_PLUGINHOST_VST3=1
        "INSPECTOR_VERSION=\"${INSPECTOR_VERSION_TEXT}\"")

target_link_libraries(Inspector
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# The test plugin for the checks: simple modes whose insides we know exactly, so the checks can see if Inspector
# measures the right numbers. Only for the checks; never installed. Never change its PLUGIN_CODE either.
juce_add_plugin(InspectorTestFx
    VERSION ${INSPECTOR_VERSION_NUMBER}
    COMPANY_NAME "Kursat"
    PLUGIN_MANUFACTURER_CODE Kurs
    PLUGIN_CODE Itfx
    FORMATS VST3
    PRODUCT_NAME "Inspector Test FX"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(InspectorTestFx
    PRIVATE
        testfx/Source/TestFxProcessor.cpp)

target_compile_definitions(InspectorTestFx
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(InspectorTestFx
    PRIVATE
        juce::juce_audio_processors
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# Test program: Inspector's own code (built in), driven like a DAW does, loading Inspector Test FX.
juce_add_console_app(AnalyzerTest
    VERSION ${INSPECTOR_VERSION_NUMBER}
    PRODUCT_NAME "Analyzer Test")

target_sources(AnalyzerTest
    PRIVATE
        plugin/Source/Analysis.cpp
        plugin/Source/Chain.cpp
        plugin/Source/CustomAmp.cpp
        plugin/Source/LiveView.cpp
        plugin/Source/Measure.cpp
        plugin/Source/Model.cpp
        plugin/Source/MeasurePanel.cpp
        plugin/Source/NativeClip.cpp
        plugin/Source/Plot.cpp
        plugin/Source/PluginEditor.cpp
        plugin/Source/PluginProcessor.cpp
        plugin/Source/Report.cpp
        plugin/Source/ResultsView.cpp
        plugin/Source/SignalGenerator.cpp
        tests/AnalyzerTest.cpp)

target_compile_definitions(AnalyzerTest
    PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_PLUGINHOST_VST3=1
        "JucePlugin_Name=\"Inspector\""
        "JucePlugin_Manufacturer=\"Kursat\""
        JUCE_MODAL_LOOPS_PERMITTED=1
        "INSPECTOR_VERSION=\"${INSPECTOR_VERSION_TEXT}\"")

target_link_libraries(AnalyzerTest
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# The checks load the test plugin, so build it first.
add_dependencies(AnalyzerTest InspectorTestFx_VST3)
