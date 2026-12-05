# WS-010: motor de audio (core/src/audio). Se compila dentro de backlinedsp-core. El puente JUCE (JuceAudioEngine.cpp,
# JuceRuntime.cpp) usa backlinedsp-juce en PRIVATE: las cabeceras públicas siguen sin JUCE (ADR-0005 §8).
set(BACKLINEDSP_AUDIO_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/AsioProbe.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/AudioCallbackCore.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/AudioEngine.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/CadenceProbe.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/DeviceCatalog.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/DeviceProber.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/EngineStateMachine.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/JuceAudioEngine.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/JuceRuntime.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/LoopbackProbe.cpp" # WS-054
    "${CMAKE_CURRENT_SOURCE_DIR}/MeterBank.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/PassthroughRenderer.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/SystemAudioWarmUp.cpp" # WS-241
    "${CMAKE_CURRENT_SOURCE_DIR}/XrunDetector.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/XrunTracker.cpp") # WS-153
file(GLOB BACKLINEDSP_AUDIO_HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.h")

target_sources(backlinedsp-core PRIVATE ${BACKLINEDSP_AUDIO_SOURCES} ${BACKLINEDSP_AUDIO_HEADERS})
source_group("src/audio" FILES ${BACKLINEDSP_AUDIO_SOURCES} ${BACKLINEDSP_AUDIO_HEADERS})

# WS-023: JUCE (incluido juce_audio_devices y sus definiciones) viene de backlinedsp-juce, enlazado en core/CMakeLists.txt.
# El puente JUCE sólo se compila aquí; las cabeceras públicas siguen sin JUCE.

if(MSVC)
    set_source_files_properties(${BACKLINEDSP_AUDIO_SOURCES} PROPERTIES COMPILE_OPTIONS "/utf-8")
endif()
