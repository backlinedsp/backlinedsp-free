#pragma once

// Fábrica interna del escáner con opciones (WS-013). Los tests la usan para apuntar a un ejecutable hijo de prueba,
// a carpetas temporales y a un plazo corto por archivo. La fábrica pública createPluginScanner() usa el ejecutable
// actual con `--scan-worker`, las carpetas de los formatos integrados y kScanTimeoutPerFileSeconds. No es API pública.

#include "backlinedsp/plugins/PluginScanner.h"

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace backlinedsp::scan_detail
{
/// Un formato que se sabe buscar por archivo y las carpetas donde mirar.
struct ScannerFormatSpec
{
    PluginFormatId id = PluginFormatId::Vst3;
    std::vector<std::filesystem::path> searchPaths;
};

struct ScannerOptions
{
    std::filesystem::path workerExecutable; ///< vacío = el ejecutable en curso
    std::vector<std::string> workerArgs{"--scan-worker"};
    std::chrono::milliseconds fileTimeout{kScanTimeoutPerFileSeconds * 1000};
    std::vector<ScannerFormatSpec> formats; ///< vacío = los formatos integrados de este SO
};

/// nullptr si `catalog` no es el de createPluginCatalog(). @thread main @owner el llamante @blocking no
std::unique_ptr<PluginScanner> createScannerWith(PluginCatalog& catalog, ScannerOptions options);
} // namespace backlinedsp::scan_detail
