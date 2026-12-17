#include "backlinedsp/ui/rack/ModeNav.h"

#include "backlinedsp/i18n/I18n.h"

#include <array>

namespace backlinedsp::ui
{
ModeNav goTo(const ModeNav& s, Mode m, NavEffects& fx) noexcept
{
    fx = {};
    fx.hideEditor = s.layer == Layer::Plugin;
    ModeNav out;
    out.mode = m;
    return out; // cambiar de modo cierra cualquier capa, también Ajustes (AppShell cierra la pantalla por su lado)
}

ModeNav openPlugin(const ModeNav& s, PluginId p, NavEffects& fx) noexcept
{
    fx = {};
    ModeNav out = s;
    out.layer = Layer::Plugin;
    out.plugin = p;
    fx.showEditor = true;
    return out;
}

ModeNav openLibrary(const ModeNav& s, ChannelId c, bool showMode, NavEffects& fx) noexcept
{
    fx = {};
    if (showMode)
        return s;
    fx.hideEditor = s.layer == Layer::Plugin;
    ModeNav out = s;
    out.layer = Layer::Library;
    out.channel = c;
    return out;
}

ModeNav back(const ModeNav& s, NavEffects& fx) noexcept
{
    fx = {};
    fx.hideEditor = s.layer == Layer::Plugin;
    ModeNav out = s;
    out.layer = Layer::None;
    out.plugin = {};
    out.channel = {};
    return out;
}

ModeNav openSettings(const ModeNav& s) noexcept
{
    ModeNav out = s;
    if (out.layer == Layer::None) // sobre el panel de un plugin o el cajón, Ajustes los tapa pero no los sustituye
        out.layer = Layer::Settings;
    return out;
}

ModeNav closeSettings(const ModeNav& s) noexcept
{
    ModeNav out = s;
    if (out.layer == Layer::Settings)
        out.layer = Layer::None;
    return out;
}

std::optional<Mode> modeForDigit(int digit) noexcept
{
    return digit >= 1 && digit <= kModeCount ? std::optional<Mode>(kModes[static_cast<std::size_t>(digit - 1)])
                                             : std::nullopt;
}

int modeIndex(Mode m) noexcept
{
    return static_cast<int>(m);
}

int digitForMode(Mode m) noexcept
{
    return modeIndex(m) + 1;
}

std::optional<Mode> modeFromIndex(int index) noexcept
{
    return index >= 0 && index < kModeCount ? std::optional<Mode>(kModes[static_cast<std::size_t>(index)])
                                            : std::nullopt;
}

const char* modeLabel(Mode m) noexcept
{
    // WS-299: el rótulo sale del catálogo. El puntero vale hasta la siguiente llamada con el mismo modo (hilo de
    // mensajes).
    const int i = modeIndex(m);
    if (i < 0 || i >= kModeCount)
        return "";
    thread_local std::array<std::string, kModeCount> text;
    auto& slot = text[static_cast<std::size_t>(i)];
    switch (m)
    {
    case Mode::Rack:
        slot = i18n::tr("app.shell.mode.rack");
        break;
    case Mode::Chain:
        slot = i18n::tr("app.shell.mode.chain");
        break;
    case Mode::Cues:
        slot = i18n::tr("app.shell.mode.cues");
        break;
    case Mode::Channels:
        slot = i18n::tr("app.shell.mode.channels");
        break;
    case Mode::Mapping:
        slot = i18n::tr("app.shell.mode.mapping");
        break;
    }
    return slot.c_str();
}

const char* modeKey(Mode m) noexcept
{
    switch (m)
    {
    case Mode::Rack:
        return "rack";
    case Mode::Chain:
        return "chain";
    case Mode::Cues:
        return "cues";
    case Mode::Channels:
        return "channels";
    case Mode::Mapping:
        return "mapping";
    }
    return "";
}

std::optional<Mode> modeFromKey(const std::string& key) noexcept
{
    for (const auto m : kModes)
        if (key == modeKey(m))
            return m;
    if (key == "snapshots") // alias de `view:snapshots`
        return Mode::Cues;
    return std::nullopt;
}

bool isModeAvailable(Mode) noexcept
{
    return true; // WS-114 (c): Mapping (bloque d) y Canales (bloque c) ya existen: no queda ningún modo atenuado
}

bool canEnter(Mode m, bool /*showMode*/) noexcept
{
    return isModeAvailable(m);
}

std::string modeUnavailableReason(Mode m)
{
    return isModeAvailable(m) ? std::string() : i18n::tr("app.shell.mode.unavailable");
}
} // namespace backlinedsp::ui
