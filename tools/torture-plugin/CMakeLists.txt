# WS-020: plugin VST3 (AU en macOS) de tortura. Es un DLL aparte con su propia copia de JUCE (no enlaza backlinedsp-juce:
# no hay ODR con el host). Nunca se copia a carpetas del sistema: los tests lo cargan por la ruta del árbol de build.
# Ver README.md.

if(NOT DEFINED juce_SOURCE_DIR)
    message(FATAL_ERROR "tools/torture-plugin necesita JUCE de cmake/BacklineDSPDependencies.cmake")
endif()

set(_ws_torture_formats VST3)
if(APPLE)
    list(APPEND _ws_torture_formats AU)
endif()

juce_add_plugin(ws-torture
    FORMATS ${_ws_torture_formats}
    PRODUCT_NAME "BacklineDSP Torture"
    COMPANY_NAME "BacklineDSP"
    PLUGIN_MANUFACTURER_CODE Wstg
    PLUGIN_CODE Tort
    COPY_PLUGIN_AFTER_BUILD FALSE
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE
    VST3_CATEGORIES Fx
    AU_MAIN_TYPE kAudioUnitType_Effect)

target_sources(ws-torture PRIVATE
    TortureAllocations.cpp
    TortureConfig.cpp
    TortureEditor.cpp
    TortureProcessor.cpp)

target_compile_definitions(ws-torture PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(ws-torture
    PRIVATE
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

if(MSVC)
    target_compile_options(ws-torture PRIVATE /utf-8)
endif()

set_target_properties(ws-torture PROPERTIES FOLDER "tools")
