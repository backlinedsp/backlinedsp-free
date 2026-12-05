# WS-138: cabecera precompilada SÓLO para los objetivos de tests y capturas (nunca para el producto).
#
# Cada test compilaba por su cuenta Catch2, nlohmann/json, la biblioteca estándar y (los de UI) las cabeceras de JUCE y de
# AppShell: ~3 s por archivo en tests de lógica y 8-19 s en los de UI, repetidos en ~700 archivos. Se crean dos
# propietarios de PCH (bibliotecas estáticas de un archivo) y cada objetivo de test la REUTILIZA (REUSE_FROM): la PCH se
# compila una vez por propietario, no una vez por objetivo.
#   basic: std + Catch2 + nlohmann/json                      (core/tests/pch/WsTestPch.h)
#   ui:    basic + backlinedsp/ui/AppShell.h (arrastra JUCE)   (core/ui/tests/pch/WsUiTestPch.h)
# La opción -DBACKLINEDSP_TEST_PCH=OFF la desactiva (A/B de tiempos y diagnóstico). No cambia banderas del producto.
option(BACKLINEDSP_TEST_PCH "Cabecera precompilada para los objetivos de tests (WS-138)" ON)

function(_backlinedsp_test_pch_owner name header)
    if(TARGET ${name})
        return()
    endif()
    set(_cpp "${CMAKE_CURRENT_BINARY_DIR}/${name}.cpp")
    file(WRITE "${_cpp}" "// Generado por cmake/BacklineDSPTestPch.cmake (WS-138). No editar.\nnamespace backlinedsp_test_pch { int anchor = 0; }\n")
    add_library(${name} STATIC "${_cpp}")
    set_target_properties(${name} PROPERTIES FOLDER "tests")
    target_compile_features(${name} PRIVATE cxx_std_20)
    target_link_libraries(${name} PRIVATE Catch2::Catch2 nlohmann_json::nlohmann_json)
    if(MSVC)
        target_compile_options(${name} PRIVATE /W4 /permissive- /utf-8)
    endif()
    target_precompile_headers(${name} PRIVATE "${header}")
endfunction()

# backlinedsp_test_pch(<objetivo> <basic|juce|ui>)
#   MSVC avisa (C4651) si la PCH y el archivo que la reutiliza no comparten las definiciones de línea de comandos, así que
#   hay un propietario por familia de definiciones: basic (sin JUCE), juce (con las de backlinedsp-juce) y ui (backlinedsp-ui).
function(backlinedsp_test_pch target kind)
    if(NOT BACKLINEDSP_TEST_PCH OR NOT TARGET ${target})
        return()
    endif()
    # WS-240: el generador Xcode precompila la cabecera compartida en el contexto del primer objetivo que la consume (no en
    # el del propietario), con SUS rutas de inclusión. Un test que no enlaza nlohmann/json (p. ej. backlinedsp-ui-tests)
    # fallaba con «'nlohmann/json.hpp' file not found». Se le dan las mismas dependencias que al propietario. Sólo con Xcode:
    # Visual Studio y Ninja no cambian.
    if(CMAKE_GENERATOR STREQUAL "Xcode")
        target_link_libraries(${target} PRIVATE Catch2::Catch2 nlohmann_json::nlohmann_json)
    endif()
    if(kind STREQUAL "ui")
        _backlinedsp_test_pch_owner(backlinedsp-test-pch-ui "${PROJECT_SOURCE_DIR}/core/ui/tests/pch/WsUiTestPch.h")
        target_link_libraries(backlinedsp-test-pch-ui PRIVATE backlinedsp-ui)
        target_precompile_headers(${target} REUSE_FROM backlinedsp-test-pch-ui)
    elseif(kind STREQUAL "juce")
        _backlinedsp_test_pch_owner(backlinedsp-test-pch-juce "${PROJECT_SOURCE_DIR}/core/tests/pch/WsTestPch.h")
        target_link_libraries(backlinedsp-test-pch-juce PRIVATE backlinedsp-juce)
        target_precompile_headers(${target} REUSE_FROM backlinedsp-test-pch-juce)
    else()
        _backlinedsp_test_pch_owner(backlinedsp-test-pch-basic "${PROJECT_SOURCE_DIR}/core/tests/pch/WsTestPch.h")
        target_precompile_headers(${target} REUSE_FROM backlinedsp-test-pch-basic)
    endif()
endfunction()
