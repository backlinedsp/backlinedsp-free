# WS-261 (parte c de WS-190): tests y capturas offscreen de la Free. Sin ventana de escritorio, sin dispositivo de audio y
# sin entrada simulada.
include(Catch)

# WS-250: temporales de test dentro de build/<preset>/t (ver cmake/BacklineDSPTestTmp.cmake).
link_libraries(backlinedsp-test-tmp)

# Capturas del panel de cortes, la paleta y Ajustes, para compararlas antes y después de llevarse «Procesos» a la Pro.
add_executable(backlinedsp-ws261-capture Ws261Capture.cpp)
target_link_libraries(backlinedsp-ws261-capture PRIVATE backlinedsp-ui)
target_include_directories(backlinedsp-ws261-capture PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../app")
target_compile_definitions(backlinedsp-ws261-capture PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-ws261-capture PRIVATE /W4 /permissive- /utf-8)
endif()

# La línea sobre la Pro (free/app/EditionNote.h): texto exacto y lugar en Ajustes.
add_executable(backlinedsp-free-tests Ws261FreeTests.cpp Ws269eFreeTests.cpp) # WS-269 (d2e): la Free no tiene la sección Licencia
target_link_libraries(backlinedsp-free-tests PRIVATE backlinedsp-ui Catch2::Catch2WithMain)
target_include_directories(backlinedsp-free-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../app")
target_compile_definitions(backlinedsp-free-tests PRIVATE
    "BACKLINEDSP_RACK_FIXTURE=\"${PROJECT_SOURCE_DIR}/core/tests/fixtures/session-v1-example.backline\"")
if(MSVC)
    target_compile_options(backlinedsp-free-tests PRIVATE /W4 /permissive- /utf-8)
endif()
catch_discover_tests(backlinedsp-free-tests PROPERTIES LABELS parallel) # sin ventanas, puertos ni motor real
