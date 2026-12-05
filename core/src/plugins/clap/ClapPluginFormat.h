#pragma once

// Formato CLAP (WS-014 a): búsqueda, descripción e instanciación sobre la capa propia de core/src/plugins/clap. Sin
// cabeceras de clap ni de JUCE. No es API pública: el motor lo obtiene con createBuiltInPluginFormats().

#include "backlinedsp/plugins/PluginFormat.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace backlinedsp::plugins_detail
{
/// Carpetas estándar de CLAP en este SO (entry.h): las de la raíz simbólica $CLAP y $CLAP_USER y, después, las de la
/// variable de entorno CLAP_PATH (separadas por ';' en Windows y ':' en el resto), sin repetir.
/// @thread any @owner devuelve una copia @blocking no
std::vector<std::filesystem::path> clapSearchPaths();

/// Una descripción del escáner y, si se pidió, la latencia leída activando el plugin.
struct ClapDescribed
{
    PluginDescription description;
    std::optional<int> latencySamples; ///< con probeLatency: latencia tras activate a 48 kHz y bloques de 512
};

/// describeFile() con sonda opcional de latencia (PluginDescription no tiene campo de latencia). Lanza
/// std::runtime_error si el binario no carga o init falla (el escáner lo informa como LoadError); lista vacía si el
/// archivo no es un CLAP. @thread scan (o main en los tests) @owner devuelve una copia @blocking sí (carga el binario)
std::vector<ClapDescribed> describeClapFile(const std::filesystem::path& file, bool probeLatency);

/// Formato CLAP. @thread main @owner el llamante recibe la propiedad @blocking no
std::unique_ptr<PluginFormat> createClapFormat();
} // namespace backlinedsp::plugins_detail
