# WS-011: grafo de audio (core/src/graph). Se compila dentro de backlinedsp-core. Sin JUCE (ADR-0006, ADR-0005 §8).
set(BACKLINEDSP_GRAPH_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/AudioGraphImpl.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/DelayLine.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/GraphCommitter.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/GraphCompiler.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/GraphExchange.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/PlanExecutor.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Rack.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Transition.cpp")
file(GLOB BACKLINEDSP_GRAPH_HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.h")

target_sources(backlinedsp-core PRIVATE ${BACKLINEDSP_GRAPH_SOURCES} ${BACKLINEDSP_GRAPH_HEADERS})
source_group("src/graph" FILES ${BACKLINEDSP_GRAPH_SOURCES} ${BACKLINEDSP_GRAPH_HEADERS})

if(MSVC)
    set_source_files_properties(${BACKLINEDSP_GRAPH_SOURCES} PROPERTIES COMPILE_OPTIONS "/utf-8")
endif()
