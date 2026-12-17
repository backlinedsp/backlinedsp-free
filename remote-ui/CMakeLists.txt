# Remoto web (WS-037, MIT): Svelte + Vite. Sólo se añade con -DBACKLINEDSP_BUILD_REMOTE_UI=ON (CI sin Node lo deja en OFF).
# `npm ci` (reproducible con package-lock.json) + `npm run build` -> remote-ui/dist, y se copia a remote-ui/ junto a
# backlinedsp-free, que es donde el motor lo busca por defecto (EngineOptions::remoteUiDirectory).
# En Windows hay que invocar npm.cmd: el "npm" sin extensión es un script de sh y MSBuild lo ejecuta mal.
find_program(BACKLINEDSP_NPM NAMES npm.cmd npm)
if(NOT BACKLINEDSP_NPM)
    message(WARNING "BACKLINEDSP_BUILD_REMOTE_UI=ON pero no hay npm en el PATH (hace falta Node >= 22): se omite el remoto web")
    return()
endif()

file(GLOB_RECURSE BACKLINEDSP_REMOTE_UI_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*"
    "${CMAKE_CURRENT_SOURCE_DIR}/public/*") # WS-037 (b): manifiesto, service worker e iconos
# WS-311: los textos del remoto viven en ../i18n (catálogos y lista de idiomas); `npm run build` los convierte con scripts/i18n.mjs.
file(GLOB BACKLINEDSP_REMOTE_UI_I18N CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/../i18n/languages.json"
    "${CMAKE_CURRENT_SOURCE_DIR}/../i18n/remote/*.json"
    "${CMAKE_CURRENT_SOURCE_DIR}/scripts/i18n.mjs")
set(BACKLINEDSP_REMOTE_UI_STAMP "${CMAKE_CURRENT_BINARY_DIR}/remote-ui-build.stamp")

add_custom_command(
    OUTPUT "${BACKLINEDSP_REMOTE_UI_STAMP}"
    COMMAND "${BACKLINEDSP_NPM}" ci --no-audit --no-fund
    COMMAND "${BACKLINEDSP_NPM}" run build
    COMMAND "${CMAKE_COMMAND}" -E touch "${BACKLINEDSP_REMOTE_UI_STAMP}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    DEPENDS package.json package-lock.json vite.config.ts svelte.config.js index.html ${BACKLINEDSP_REMOTE_UI_SOURCES} ${BACKLINEDSP_REMOTE_UI_I18N}
    COMMENT "remote-ui: npm ci && npm run build"
    VERBATIM)

add_custom_target(remote-ui ALL DEPENDS "${BACKLINEDSP_REMOTE_UI_STAMP}")

# Copia dist/ junto al ejecutable de Free. (La edición de pago lo hace por su cuenta.)
if(TARGET backlinedsp-free)
    add_dependencies(remote-ui backlinedsp-free)
    add_custom_command(TARGET remote-ui POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "$<TARGET_FILE_DIR:backlinedsp-free>/remote-ui"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/dist" "$<TARGET_FILE_DIR:backlinedsp-free>/remote-ui"
        COMMENT "remote-ui: copiando dist/ junto a backlinedsp-free"
        VERBATIM)
endif()
