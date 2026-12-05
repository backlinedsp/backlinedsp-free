# BacklineDSP Free (AGPLv3). Depende sólo de core/.
juce_add_gui_app(backlinedsp-free
    PRODUCT_NAME "BacklineDSP Free"
    COMPANY_NAME "BacklineDSP"
    # WS-230 (c): identificador de paquete EXPLÍCITO (antes JUCE lo derivaba de la compañía y el nombre).
    BUNDLE_ID "com.backlinedsp.free"
    # WS-240: sin NSMicrophoneUsageDescription en el Info.plist, macOS cierra la app al abrir una entrada de audio. Se
    # declara aquí (y no sólo en make-dmg.sh) para que la app del build también sea válida. Sólo afecta a macOS.
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "BacklineDSP necesita acceder a las entradas de audio para procesar el sonido en directo con tus plugins."
    VERSION ${PROJECT_VERSION})

# WS-230 (c): PRODUCT_NAME es el nombre visible («BacklineDSP Free»). En Windows el ejecutable se llama `backlinedsp-free.exe`
# (sin espacios, para scripts y CI). En macOS NO se toca OUTPUT_NAME: JUCE/Xcode derivan de PRODUCT_NAME tanto la carpeta del
# .app como CFBundleExecutable, y forzar otro nombre dejó un Info.plist sin CFBundleExecutable utilizable (ejecución n.º 7 de
# Actions). En macOS el bundle del build es «BacklineDSP Free.app» (binario «BacklineDSP Free»); make-dmg.sh lo localiza y lee
# el nombre del binario del Info.plist, sin darlo por supuesto.
if(NOT APPLE)
    set_target_properties(backlinedsp-free PROPERTIES OUTPUT_NAME "backlinedsp-free")
endif()

target_sources(backlinedsp-free PRIVATE app/Main.cpp)

# WS-132: commit corto para `--version` (se calcula al configurar; sin git queda "desconocido").
find_package(Git QUIET)
set(BACKLINEDSP_GIT_COMMIT "desconocido")
if(Git_FOUND)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short HEAD
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        OUTPUT_VARIABLE _ws_commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _ws_commit_rc)
    if(_ws_commit_rc EQUAL 0 AND NOT _ws_commit STREQUAL "")
        set(BACKLINEDSP_GIT_COMMIT "${_ws_commit}")
    endif()
endif()
target_compile_definitions(backlinedsp-free PRIVATE BACKLINEDSP_GIT_COMMIT="${BACKLINEDSP_GIT_COMMIT}")

# WS-023: las definiciones de JUCE (JUCE_ASIO, JUCE_WEB_BROWSER...) viven en backlinedsp-juce (cmake/BacklineDSPJuce.cmake).
# ASIO (SDK GPLv3 incluido en JUCE 8.0.16) se activa ahí en los árboles sin la edición de pago.

target_link_libraries(backlinedsp-free
    PRIVATE
        backlinedsp-core
        backlinedsp-ui
        backlinedsp-juce
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# WS-261: capturas offscreen (y, tras la tarea c, el test de la línea sobre la Pro) de la edición Free.
if(BACKLINEDSP_BUILD_TESTS)
    add_subdirectory(tests)
endif()
