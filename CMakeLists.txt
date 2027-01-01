cmake_minimum_required(VERSION 3.22)
project(PsrRhythmic VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

option(PSR_BUILD_PLUGIN "Build the JUCE plugin (off = portable engine and tests only)" ON)
option(PSR_INSTALL_PLUGIN "Copy the built plugins into the user's plug-in folders" OFF)

# ---- Portable engine: no JUCE below this line --------------------------------
add_library(psr_engine STATIC
    Source/dsp/FmChips.cpp
    Source/dsp/ymfm/ymfm_adpcm.cpp
    Source/dsp/ymfm/ymfm_opl.cpp
    Source/dsp/ymfm/ymfm_opq.cpp
    Source/dsp/ymfm/ymfm_pcm.cpp)
target_include_directories(psr_engine PUBLIC Source/dsp)
set_target_properties(psr_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)

enable_testing()
add_executable(EngineTests tests/EngineTests.cpp)
target_link_libraries(EngineTests PRIVATE psr_engine)
foreach(group tuning aliasing drums behaviour designer)
    add_test(NAME engine-${group} COMMAND EngineTests ${group})
endforeach()

# ---- JUCE wrapper ------------------------------------------------------------
if(PSR_BUILD_PLUGIN)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/JUCE/CMakeLists.txt")
        add_subdirectory(external/JUCE EXCLUDE_FROM_ALL)
    else()
        include(FetchContent)
        FetchContent_Declare(JUCE
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG 9.0.7
            GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(JUCE)
    endif()

    set(shared_sources
        Source/plugin/Instruments.cpp
        Source/plugin/PluginProcessor.cpp
        Source/plugin/PluginEditor.cpp)
    set(shared_definitions JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)

    # One plugin per instrument; they differ only in which InstrumentId they create.
    function(psr_add_plugin target instrument code product)
        string(REPLACE " " "" bundle "${product}")
        juce_add_plugin(${target}
            PRODUCT_NAME "${product}"
            COMPANY_NAME "PSR"
            BUNDLE_ID com.psr.${bundle}
            PLUGIN_MANUFACTURER_CODE Psrx
            PLUGIN_CODE ${code}
            FORMATS AU VST3 Standalone
            IS_SYNTH TRUE
            NEEDS_MIDI_INPUT TRUE
            EDITOR_WANTS_KEYBOARD_FOCUS TRUE     # typed notes play while the window has the focus
            COPY_PLUGIN_AFTER_BUILD ${PSR_INSTALL_PLUGIN}
            VST3_CATEGORIES Instrument Synth
            AU_MAIN_TYPE kAudioUnitType_MusicDevice)
        target_sources(${target} PRIVATE ${shared_sources})
        target_compile_definitions(${target} PUBLIC ${shared_definitions} PSR_INSTRUMENT=${instrument})
        target_link_libraries(${target}
            PRIVATE psr_engine juce::juce_audio_utils juce::juce_dsp
            PUBLIC juce::juce_recommended_config_flags)
        if(APPLE)   # ad-hoc signature, enough for local use; distribution needs a Developer ID
            foreach(format AU Standalone)
                add_custom_command(TARGET ${target}_${format} POST_BUILD
                    COMMAND codesign --force --sign - "$<TARGET_BUNDLE_DIR:${target}_${format}>" VERBATIM)
            endforeach()
        endif()
    endfunction()

    psr_add_plugin(PsrYm2413        ym2413        Ps24 "PSR YM2413")
    psr_add_plugin(PsrYm3806        ym3806        Ps38 "PSR YM3806")
    psr_add_plugin(Rhythmic6        rhythmic6     PsR6 "Rhythmic 6")
    psr_add_plugin(PsrFmDrums       fmDrums       PsFd "PSR FM Drums")
    psr_add_plugin(Rhythmic6Drums   rhythmicDrums PsRd "Rhythmic 6 Drums")
    psr_add_plugin(DrumDesigner     drumDesigner  PsDd "Drum Designer")

    juce_add_console_app(PluginTests PRODUCT_NAME "PluginTests")
    target_sources(PluginTests PRIVATE tests/PluginTests.cpp ${shared_sources})
    target_compile_definitions(PluginTests PRIVATE ${shared_definitions} JucePlugin_Name="PSR" JUCE_MODAL_LOOPS_PERMITTED=1)
    target_link_libraries(PluginTests PRIVATE psr_engine juce::juce_audio_utils juce::juce_dsp juce::juce_recommended_config_flags)
    foreach(index RANGE 5)
        add_test(NAME plugin-${index} COMMAND PluginTests ${index})
    endforeach()
endif()
