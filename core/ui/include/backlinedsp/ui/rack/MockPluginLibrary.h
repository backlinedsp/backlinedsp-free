#pragma once

// Catálogo, escáner y lista negra simulados para la biblioteca de plugins (WS-033). Sin JUCE. MockEngine lo usa para
// implementar IPluginLibrarySource; el escáner avanza con advance() (MockEngine::update a 30 Hz, o las pruebas).

#include "backlinedsp/ui/rack/PluginLibraryState.h"

#include <functional>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
class MockPluginLibrary
{
public:
    static constexpr double kFilesPerSecond = 10.0;
    static constexpr int kFilesFullScan = 60;  ///< escaneo completo
    static constexpr int kFilesQuickScan = 24; ///< sólo archivos nuevos o modificados (el resto sale de la caché)

    MockPluginLibrary();

    const std::vector<PluginDescription>& catalog() const noexcept
    {
        return catalog_;
    }
    const ScannerState& scanner() const noexcept
    {
        return scanner_;
    }
    std::vector<BlacklistEntry> blacklist() const
    {
        return blacklist_;
    }
    const PluginDescription* find(PluginFormatId format, const std::string& uid) const;

    CommandResult startScan(bool rescanAll);
    CommandResult cancelScan();
    CommandResult unblacklist(const std::string& path);
    /// Avanza el escaneo en curso `seconds` segundos de reloj. true si algo cambió (y avisa al oyente).
    bool advance(double seconds);

    void setListener(std::function<void()> listener)
    {
        listener_ = std::move(listener);
    }

    /// WS-078: avisa al oyente de que algo cambió (p. ej. llegó una miniatura de catálogo).
    void notifyChanged() const
    {
        notify();
    }

    /// Sólo para pruebas: añade un archivo a la lista negra (al reintentarlo vuelve a fallar).
    void addBlacklisted(BlacklistEntry entry);

private:
    void notify() const
    {
        if (listener_)
            listener_();
    }
    void finishScan(bool cancelled);

    std::vector<PluginDescription> catalog_;
    ScannerState scanner_;
    std::vector<BlacklistEntry> blacklist_;
    std::vector<std::string> retryPaths_; ///< quitados de la lista negra: el próximo escaneo los recupera
    PluginDescription recoverable_;       ///< lo que aparece al reintentar el primer archivo de la lista negra
    double accumulated_ = 0.0;
    bool rescanAll_ = false;
    std::function<void()> listener_;
};
} // namespace backlinedsp::ui
