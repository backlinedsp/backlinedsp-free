#pragma once

// Binario CLAP cargado (WS-014): DLL en Windows, bundle en macOS, .so en Linux. Un binario se carga una sola vez por
// proceso y se comparte entre las instancias que lo usan; `clap_entry->init` se llama al cargarlo y `deinit` justo
// antes de descargarlo, cuando se suelta la última referencia (CLAP 1.2: init/deinit emparejados, ver entry.h). No es
// API pública.

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>

struct clap_plugin_entry;
struct clap_plugin_factory;

namespace backlinedsp::plugins_detail
{
/// @thread main (o scan en el proceso escáner) @owner compartido por shared_ptr entre las instancias @blocking ver
/// métodos
class ClapLibrary
{
public:
    /// Carga el binario o reutiliza el ya cargado con la misma ruta. nullptr y `error` si no se puede cargar, no
    /// exporta `clap_entry`, la versión de CLAP no es compatible o `init` falla. `notAPlugin` = el binario cargó pero
    /// no es CLAP.
    /// @thread main @owner el llamante recibe una referencia compartida @blocking sí (carga el binario)
    static std::shared_ptr<ClapLibrary> open(const std::filesystem::path& file, std::string& error,
                                             bool* notAPlugin = nullptr);

    /// Binarios cargados ahora mismo en este proceso (tests de descarga). @thread main @owner valor @blocking no
    static std::size_t openCount();

    /// Llama a `deinit` y descarga el binario. @thread main @blocking sí (descarga el binario)
    ~ClapLibrary();

    ClapLibrary(const ClapLibrary&) = delete;
    ClapLibrary& operator=(const ClapLibrary&) = delete;

    /// Factoría de plugins (`clap.plugin-factory`); nullptr si el binario no la ofrece.
    /// @thread any @owner puntero prestado, válido mientras viva la biblioteca @blocking rt
    const clap_plugin_factory* pluginFactory() const noexcept
    {
        return factory_;
    }

    /// Ruta con la que se cargó. @thread any @owner referencia prestada @blocking rt
    const std::filesystem::path& path() const noexcept
    {
        return path_;
    }

private:
    ClapLibrary() = default;

    void unload() noexcept;

    std::filesystem::path path_;
    std::string key_;
    void* handle_ = nullptr; ///< HMODULE, CFBundleRef o handle de dlopen
    const clap_plugin_entry* entry_ = nullptr;
    const clap_plugin_factory* factory_ = nullptr;
    bool initialized_ = false;
};
} // namespace backlinedsp::plugins_detail
