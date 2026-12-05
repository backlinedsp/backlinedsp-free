# WS-250 (a): carpeta temporal de los tests DENTRO del repositorio.
#
# Regla del proyecto (2026-11-21): nada se borra fuera del repositorio, y los tests creaban y borraban temporales en la carpeta
# temporal del sistema. La biblioteca OBJECT `backlinedsp-test-tmp` hace dos cosas, sólo para tests:
#   1. Su inicialización estática (antes de `main`) fija TMP, TEMP, TMPDIR y TEMPDIR a `<raíz>/sys`, así que todo lo que el
#      test, el producto que ejecuta o sus procesos hijos pidan a la carpeta temporal cae en `build/<preset>/t/sys`.
#   2. Ofrece `ScratchDir` (core/tests/support/TestTmp.h), una carpeta única por uso que borra sólo ella misma.
# Cada CMakeLists de tests la enlaza con `link_libraries(backlinedsp-test-tmp)` (ámbito de carpeta). La raíz por defecto es
# `${CMAKE_BINARY_DIR}/t` (por preset); BACKLINEDSP_TEST_TMP la cambia en ejecución, pero sólo dentro del repositorio.
if(BACKLINEDSP_BUILD_TESTS AND NOT TARGET backlinedsp-test-tmp)
    add_library(backlinedsp-test-tmp OBJECT
        "${PROJECT_SOURCE_DIR}/core/tests/support/TestTmp.cpp")
    target_compile_features(backlinedsp-test-tmp PUBLIC cxx_std_20)
    target_include_directories(backlinedsp-test-tmp PUBLIC "${PROJECT_SOURCE_DIR}/core/tests/support")
    target_compile_definitions(backlinedsp-test-tmp PUBLIC
        "BACKLINEDSP_TEST_TMP_ROOT=\"${CMAKE_BINARY_DIR}/t\""
        "BACKLINEDSP_SOURCE_ROOT=\"${PROJECT_SOURCE_DIR}\"")
    set_target_properties(backlinedsp-test-tmp PROPERTIES FOLDER "tests")
    if(MSVC)
        target_compile_options(backlinedsp-test-tmp PRIVATE /W4 /permissive- /utf-8)
    endif()
endif()
