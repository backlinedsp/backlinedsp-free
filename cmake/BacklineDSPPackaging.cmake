# Empaquetado de BacklineDSP Free (WS-041). Define el target `package-free`, que compila backlinedsp-free y backlinedsp-cli
# y ejecuta tools/package.sh con el preset en uso. No hay pasos manuales:
#     cmake --preset win-msvc && cmake --build --preset win-msvc --target package-free
# Opción BACKLINEDSP_PACKAGE_OUTPUT_DIR: carpeta de salida (por defecto <build>/package).
# Los secretos de firma (WS_SIGN_*, WS_APPLE_*) se leen del entorno; nunca se guardan en la caché de CMake.

set(BACKLINEDSP_PACKAGING_REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
set(BACKLINEDSP_PACKAGE_OUTPUT_DIR "" CACHE PATH "Carpeta de salida de package-free (vacío: <build>/package)")

function(backlinedsp_add_package_target)
    # Git Bash primero: en Windows, `bash` a secas puede ser el de WSL.
    find_program(BACKLINEDSP_BASH bash
        HINTS "$ENV{ProgramFiles}/Git/bin" "$ENV{ProgramFiles}/Git/usr/bin" "$ENV{LOCALAPPDATA}/Programs/Git/bin")
    if(NOT BACKLINEDSP_BASH)
        message(STATUS "package-free: no se encontró bash; el target no se crea")
        return()
    endif()

    set(out_dir "${BACKLINEDSP_PACKAGE_OUTPUT_DIR}")
    if(out_dir STREQUAL "")
        set(out_dir "${CMAKE_BINARY_DIR}/package")
    endif()

    # Nombre del preset = nombre de la carpeta de build (binaryDir = build/${presetName}).
    get_filename_component(preset_name "${CMAKE_BINARY_DIR}" NAME)
    set(config "$<CONFIG>")

    add_custom_target(package-free
        COMMAND "${CMAKE_COMMAND}" -E env "BACKLINEDSP_PACKAGE_OUTPUT_DIR=${out_dir}"
                "${BACKLINEDSP_BASH}" "${BACKLINEDSP_PACKAGING_REPO_ROOT}/tools/package.sh"
                --preset "${preset_name}" --config "${config}" --out "${out_dir}"
        DEPENDS backlinedsp-free backlinedsp-cli
        WORKING_DIRECTORY "${BACKLINEDSP_PACKAGING_REPO_ROOT}"
        COMMENT "Empaquetando BacklineDSP Free (tools/package.sh)"
        VERBATIM)
    set_target_properties(package-free PROPERTIES FOLDER "packaging")
endfunction()
