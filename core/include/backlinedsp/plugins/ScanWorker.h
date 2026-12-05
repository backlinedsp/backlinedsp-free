#pragma once

// Rol `--scan-worker` (WS-013): el proceso hijo que carga los plugins para describirlos. El motor nunca llama a esto en
// su propio proceso; PluginScanner lanza el ejecutable con `--scan-worker --scan-list=<archivo>` y lee su stdout.
//
// Protocolo de salida (una línea por mensaje, prefijo "WSSCAN " porque muchos plugins escriben basura en stdout):
//   WSSCAN {"ready":true}
//   WSSCAN {"begin":3}                                   antes de cargar el archivo 3 de la lista
//   WSSCAN {"file":3,"descriptions":[{...}]}             o {"file":3,"failure":"NotAPlugin"|"LoadError"}
//   WSSCAN {"done":true}
// Lista de entrada: una línea por archivo, "FORMATO<TAB>ruta" en UTF-8 (FORMATO = VST3, AU, CLAP...).

#include "backlinedsp/plugins/PluginTypes.h"

#include <filesystem>
#include <functional>
#include <iosfwd>
#include <vector>

namespace backlinedsp
{
/// Describe un archivo concreto. Puede lanzar una excepción (se informa como LoadError) o devolver una lista vacía
/// (NotAPlugin). @thread scan (proceso escáner) @owner devuelve una copia @blocking sí (carga el binario)
using ScanDescribeFn = std::function<std::vector<PluginDescription>(PluginFormatId, const std::filesystem::path&)>;

/// Bucle del proceso escáner con una función de descripción propia (tests y ejecutables de prueba). Devuelve 0 si
/// terminó la lista, 2 si no pudo leerla. @thread scan @owner sin transferencia @blocking sí
int runScanWorkerWith(const std::filesystem::path& listFile, std::ostream& out, const ScanDescribeFn& describe);

/// `--scan-worker`: describe con los formatos integrados (PluginFormat::describeFile). Llamar desde el hilo de
/// mensajes de la app JUCE. @thread scan (main del proceso hijo) @owner sin transferencia @blocking sí
int runScanWorker(const std::filesystem::path& listFile, std::ostream& out);
} // namespace backlinedsp
