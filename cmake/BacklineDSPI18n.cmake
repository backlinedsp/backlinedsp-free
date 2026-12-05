# WS-259 / ADR-0019: catálogos de idioma incrustados en el binario.
#
#   backlinedsp_embed_catalogs(<objetivo> <identificador> <carpeta>)
#
# Recorre `<carpeta>/<dominio>/<idioma>.json` y `<carpeta>/languages.json`, y añade al <objetivo>:
#   - una unidad por archivo (sus bytes, en el directorio de build): un catálogo modificado recompila sólo esa unidad;
#   - un registro `backlinedsp_i18n_embedded_<identificador>()` que devuelve la tabla de `EmbeddedEntry`
#     (el registro sólo cambia si se añade o quita un archivo: la lista se vuelve a leer al configurar).
# La Pro la reutiliza con su propia carpeta e identificador. Nada de lo generado se versiona.
function(backlinedsp_embed_catalogs target id dir)
    set(_gen "${CMAKE_CURRENT_BINARY_DIR}/i18n-gen/${id}")
    file(MAKE_DIRECTORY "${_gen}")
    file(GLOB _files CONFIGURE_DEPENDS "${dir}/*/*.json")
    if(EXISTS "${dir}/languages.json")
        list(APPEND _files "${dir}/languages.json")
    endif()
    list(SORT _files)

    set(_externs "")
    set(_entries "")
    set(_units "")
    foreach(_file IN LISTS _files)
        get_filename_component(_lang "${_file}" NAME_WE)
        get_filename_component(_folderPath "${_file}" DIRECTORY)
        get_filename_component(_folder "${_folderPath}" NAME)
        if(_folderPath STREQUAL "${dir}")
            set(_folder "meta") # i18n/languages.json
        endif()
        string(MAKE_C_IDENTIFIER "bdsp_i18n_${id}_${_folder}_${_lang}" _sym)
        set(_unit "${_gen}/${_sym}.cpp")
        add_custom_command(
            OUTPUT "${_unit}"
            COMMAND "${CMAKE_COMMAND}" "-DIN=${_file}" "-DOUT=${_unit}" "-DSYMBOL=${_sym}"
                    -P "${PROJECT_SOURCE_DIR}/cmake/BacklineDSPEmbedFile.cmake"
            DEPENDS "${_file}" "${PROJECT_SOURCE_DIR}/cmake/BacklineDSPEmbedFile.cmake"
            COMMENT "i18n: incrustando ${_folder}/${_lang}.json"
            VERBATIM)
        list(APPEND _units "${_unit}")
        string(APPEND _externs "extern const unsigned char ${_sym}[];\nextern const unsigned long long ${_sym}_size;\n")
        string(APPEND _entries
            "        {\"${_folder}\", \"${_lang}\", std::string_view(reinterpret_cast<const char*>(${_sym}), ${_sym}_size)},\n")
    endforeach()

    set(_registryTmp "${_gen}/registry.cpp.tmp")
    set(_registry "${_gen}/registry.cpp")
    file(WRITE "${_registryTmp}"
"// Generado por cmake/BacklineDSPI18n.cmake (WS-259). No editar ni versionar.
#include <backlinedsp/i18n/Embedded.h>

#include <string_view>
#include <vector>

${_externs}
std::span<const backlinedsp::i18n::EmbeddedEntry> backlinedsp_i18n_embedded_${id}()
{
    static const std::vector<backlinedsp::i18n::EmbeddedEntry> table = {
${_entries}    };
    return table;
}
")
    configure_file("${_registryTmp}" "${_registry}" COPYONLY) # copia sólo si cambia: no recompila de más

    target_sources(${target} PRIVATE "${_registry}" ${_units})
    set_source_files_properties("${_registry}" ${_units} PROPERTIES GENERATED TRUE SKIP_PRECOMPILE_HEADERS ON)
endfunction()
