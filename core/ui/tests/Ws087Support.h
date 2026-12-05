#pragma once

// WS-087: utilidades de las pruebas y capturas de las carpetas de escaneo. Una biblioteca de mentira (catálogo a
// medida, anota lo que recibe) y una carpeta temporal propia. Nunca toca los plugins reales del usuario.

#include "TestTmp.h" // WS-250 (c): ScratchDir
#include "backlinedsp/ui/rack/PluginLibraryState.h"

#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

namespace ws087
{
namespace fs = std::filesystem;

/// Carpeta temporal única que se borra al salir.
struct TempDir
{
    TempDir() : scratch("ws087"), path(scratch.path())
    {
    } // WS-250 (c): dentro de build/<preset>/t; la borra `scratch`
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    /// Subcarpeta (se crea) con ruta normalizada con "/".
    std::string folder(const std::string& name) const
    {
        const auto p = path / name;
        fs::create_directories(p);
        return p.generic_string();
    }
    backlinedsp::testing::ScratchDir scratch;
    fs::path path;
};

/// Biblioteca de mentira: catálogo fijo, anota `setExtraScanPaths` y los `startScan`.
class StubLibrary final : public backlinedsp::ui::IPluginLibrarySource
{
public:
    const std::vector<backlinedsp::PluginDescription>& catalog() const override
    {
        return catalog_;
    }
    const backlinedsp::ui::ScannerState& scanner() const override
    {
        return scanner_;
    }
    std::vector<backlinedsp::ui::BlacklistEntry> blacklist() const override
    {
        return {};
    }
    backlinedsp::ui::CommandResult startScan(bool rescanAll) override
    {
        if (scanner_.running)
            return backlinedsp::ui::CommandResult::NoChange;
        ++scanCalls;
        lastRescanAll = rescanAll;
        extraAtScan = extra;
        return backlinedsp::ui::CommandResult::Ok;
    }
    backlinedsp::ui::CommandResult cancelScan() override
    {
        return backlinedsp::ui::CommandResult::NoChange;
    }
    backlinedsp::ui::CommandResult unblacklist(const std::string&) override
    {
        return backlinedsp::ui::CommandResult::NotFound;
    }
    backlinedsp::ui::CommandResult addPlugin(backlinedsp::ChannelId, const backlinedsp::PluginRef&, int) override
    {
        return backlinedsp::ui::CommandResult::NotFound;
    }
    void setLibraryListener(std::function<void()> listener) override
    {
        listener_ = std::move(listener);
    }
    void setExtraScanPaths(std::vector<std::string> paths) override
    {
        extra = std::move(paths);
    }

    /// Plugin sintético bajo `folder` ("<folder>/<name>.<ext>").
    void addPlugin(const std::string& folder, const std::string& name, backlinedsp::PluginFormatId format)
    {
        backlinedsp::PluginDescription d;
        d.ref.format = format;
        d.ref.uid = name;
        d.ref.name = name;
        d.ref.vendor = "Prueba";
        d.absolutePath = folder + "/" + name + (format == backlinedsp::PluginFormatId::Clap ? ".clap" : ".vst3");
        catalog_.push_back(std::move(d));
    }

    std::vector<std::string> extra;       ///< lo último que recibió setExtraScanPaths
    std::vector<std::string> extraAtScan; ///< `extra` en el momento del último startScan
    int scanCalls = 0;
    bool lastRescanAll = false;
    backlinedsp::ui::ScannerState scanner_;

private:
    std::vector<backlinedsp::PluginDescription> catalog_;
    std::function<void()> listener_;
};
} // namespace ws087
