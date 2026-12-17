# WS-285 (b-1): identificador de la compilación que muestra `--version` entre paréntesis.
#
#   backlinedsp_resolve_build_stamp(<variable>)
#
# 1. Si el árbol de fuentes es un repositorio git (tiene `.git`) y git responde: el commit corto (`git rev-parse --short HEAD`).
# 2. Si no (zip descargado del repositorio público, árbol sin `.git`): el sello de instantánea `SNAPSHOT.txt` de la raíz, que genera
#    tools/publish-public-mirror.sh con la versión y la fecha («snapshot=AAAA-MM-DD») y que NO lleva ningún hash del monorepo privado.
#    Resultado: `snapshot-AAAA-MM-DD`.
# 3. Si tampoco hay sello: `desconocido`.
# Sólo ASCII en el resultado (va a una definición de compilación entre comillas).
function(backlinedsp_resolve_build_stamp out_var)
    set(_stamp "desconocido")
    if(EXISTS "${CMAKE_SOURCE_DIR}/.git")
        find_package(Git QUIET)
        if(Git_FOUND)
            execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short HEAD
                WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
                OUTPUT_VARIABLE _commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _rc)
            if(_rc EQUAL 0 AND NOT _commit STREQUAL "")
                set(_stamp "${_commit}")
            endif()
        endif()
    endif()
    if(_stamp STREQUAL "desconocido" AND EXISTS "${CMAKE_SOURCE_DIR}/SNAPSHOT.txt")
        file(STRINGS "${CMAKE_SOURCE_DIR}/SNAPSHOT.txt" _date_line REGEX "^snapshot=[0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]$" LIMIT_COUNT 1)
        if(_date_line)
            string(REGEX REPLACE "^snapshot=" "" _date "${_date_line}")
            set(_stamp "snapshot-${_date}")
        endif()
    endif()
    set(${out_var} "${_stamp}" PARENT_SCOPE)
endfunction()
