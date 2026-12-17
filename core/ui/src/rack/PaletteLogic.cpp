#include "backlinedsp/ui/rack/PaletteLogic.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/SessionLogic.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"

#include <algorithm>
#include <cctype>

namespace backlinedsp::ui
{
namespace
{
/// Letra base de una letra latina de U+00C0..U+00FF (0 = no cambia). Indexada por (código - 0xC0).
char baseOfLatin1(unsigned code)
{
    static constexpr char table[64] = {
        'a', 'a', 'a', 'a', 'a', 'a', 0,   'c', 'e', 'e', 'e', 'e', 'i', 'i', 'i', 'i', // À-Ï
        0,   'n', 'o', 'o', 'o', 'o', 'o', 0,   'o', 'u', 'u', 'u', 'u', 'y', 0,   0,   // Ð-ß
        'a', 'a', 'a', 'a', 'a', 'a', 0,   'c', 'e', 'e', 'e', 'e', 'i', 'i', 'i', 'i', // à-ï
        0,   'n', 'o', 'o', 'o', 'o', 'o', 0,   'o', 'u', 'u', 'u', 'u', 'y', 0,   'y', // ð-ÿ
    };
    return code >= 0xC0 && code <= 0xFF ? table[code - 0xC0] : 0;
}

void addCommand(std::vector<PaletteCommand>& out, PaletteAction action, std::string title, std::string hint = {},
                SnapshotId snapshot = {}, ChannelId channel = {})
{
    PaletteCommand c;
    c.action = action;
    c.title = std::move(title);
    c.hint = std::move(hint);
    c.snapshot = snapshot;
    c.channel = channel;
    out.push_back(std::move(c));
}

std::string defaultHint(const KeyMap& keys, KeyAction action, bool mac)
{
    for (const auto& binding : keys.bindings())
        if (binding.action == action)
            return menuShortcutLabel(binding.chord, mac); // en español: «Ctrl+Espacio», «RePág»
    return {};
}

std::string menuLikeHint(const KeyMap& keys, KeyAction action, bool mac)
{
    for (const auto& binding : keys.bindings())
        if (binding.action == action)
            return menuShortcutLabel(binding.chord, mac);
    return {};
}
} // namespace

std::string foldSearchText(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        const auto byte = static_cast<unsigned char>(text[i]);
        if (byte == 0xC3 && i + 1 < text.size())
        {
            const unsigned code = 0xC0u + (static_cast<unsigned char>(text[i + 1]) - 0x80u);
            if (code == 0xDF)
            {
                out += "ss";
                ++i;
                continue;
            }
            if (const char base = baseOfLatin1(code))
            {
                out += base;
                ++i;
                continue;
            }
        }
        out += static_cast<char>(std::tolower(byte));
    }
    return out;
}

std::vector<PaletteCommand> buildPaletteCommands(const RackState& state, bool connected, const KeyMap& keys, bool mac,
                                                 int floatingWindows, bool loadNotices,
                                                 const std::vector<PaletteCommand>& extensionCommands, bool sessionBusy)
{
    const ShowModePolicy policy(state.showMode);
    std::vector<PaletteCommand> out;

    // Modos (WS-114 b, ADR-0012 decisión 5): con SHOW todos son accesibles y sus teclas valen; lo bloqueado es el
    // contenido de cada uno. Sólo el cajón de la biblioteca (Plugins) sigue fuera con SHOW: no se abre (invariante 5).
    addCommand(out, PaletteAction::ShowRack, i18n::tr("app.shell.mode.rack"),
               defaultHint(keys, KeyAction::ShowRack, mac));
    addCommand(out, PaletteAction::ShowChain, i18n::tr("app.shell.mode.chain"),
               defaultHint(keys, KeyAction::ShowChain, mac));
    addCommand(out, PaletteAction::ShowCues, i18n::tr("app.shell.mode.cues"),
               defaultHint(keys, KeyAction::ShowCues, mac));
    if (policy.isAllowed(RackCommand::AddPlugin))
        addCommand(out, PaletteAction::ShowPlugins, i18n::tr("app.palette.plugins"));
    // WS-114 (c): Canales (lista y ficha) y su subpestaña Dispositivo, que absorbe la antigua pantalla I/O. Se ven
    // también con SHOW, con patch, dispositivo y estructura atenuados.
    addCommand(out, PaletteAction::ShowChannels, i18n::tr("app.shell.mode.channels"),
               defaultHint(keys, KeyAction::ShowChannels, mac));
    addCommand(out, PaletteAction::ShowIo, i18n::tr("app.palette.io"), defaultHint(keys, KeyAction::ShowIo, mac));
    // WS-114 (d): Mapping, la tabla de lo que dispara cosas (también con SHOW, en sólo lectura).
    addCommand(out, PaletteAction::ShowMapping, i18n::tr("app.shell.mode.mapping"),
               defaultHint(keys, KeyAction::ShowMapping, mac));
    addCommand(out, PaletteAction::OpenSettings, i18n::tr("app.palette.settings")); // WS-061
    // WS-190 (b): lo que aportan las extensiones (en la Pro, «Procesos del equipo», WS-261) va aquí. Cada una dice si
    // necesita enlace y si vale con SHOW (el registro ya filtró); el orden de la lista no cambia respecto a antes.
    out.insert(out.end(), extensionCommands.begin(), extensionCommands.end());
    // WS-223 (b): los detalles de lo que pasó al abrir la sesión (sólo si hubo algo que contar; también en SHOW: sólo
    // lee).
    if (loadNotices)
    {
        addCommand(out, PaletteAction::OpenLoadNotices, i18n::tr("app.palette.loadNotices"));
        out.back().alias = i18n::tr("app.palette.loadNotices.alias");
    }
    // WS-113: las ventanas flotantes persisten al cambiar de modo; con alguna abierta se ofrece cerrarlas (también en
    // SHOW: es una preferencia de pantalla, no toca el audio ni la sesión).
    if (floatingWindows > 0)
        addCommand(out, PaletteAction::CloseFloating,
                   i18n::tr("app.palette.closeFloating", {{"count", floatingWindows}}));

    if (connected)
    {
        // WS-050 (b): el pánico se ofrece también en SHOW (ShowModePolicy lo permite) y, con él activo, se ofrece
        // apagarlo.
        if (policy.isAllowed(RackCommand::SetPanic))
            addCommand(out, state.panic.on ? PaletteAction::PanicOff : PaletteAction::PanicOn,
                       state.panic.on ? i18n::tr("app.palette.panicOff") : i18n::tr("app.palette.panicOn"),
                       defaultHint(keys, KeyAction::Panic, mac));
        if (!state.showMode && policy.isAllowed(RackCommand::SetShowMode))
            addCommand(out, PaletteAction::EnableShowMode, i18n::tr("app.palette.enableShow"));
        // WS-249 (b), ronda 3: con un diálogo del sistema abierto, un guardado en curso o la pregunta de cambios en
        // pantalla el flujo de sesiones ignora las órdenes: no se ofrecen (mismo tratamiento que SHOW).
        if (!sessionBusy)
            addCommand(out, PaletteAction::SaveSession, i18n::tr("app.palette.saveSession"),
                       defaultHint(keys, KeyAction::SaveSession, mac));
        // WS-249 (b): el resto del ciclo de sesiones. Nueva, Abrir, reciente y Volver están bloqueadas con SHOW (el
        // motor responde `show.locked`): no se ofrecen, como los Plugins. Guardar como… vale con SHOW.
        if (!sessionBusy)
            addCommand(out, PaletteAction::SaveSessionAs, i18n::tr("app.palette.saveSessionAs"),
                       menuLikeHint(keys, KeyAction::SaveSessionAs, mac));
        if (!sessionBusy && policy.isAllowed(RackCommand::NewSession))
        {
            addCommand(out, PaletteAction::NewSession, i18n::tr("app.palette.newSession"),
                       menuLikeHint(keys, KeyAction::NewSession, mac));
            addCommand(out, PaletteAction::OpenSession, i18n::tr("app.palette.openSession"),
                       menuLikeHint(keys, KeyAction::OpenSession, mac));
            for (const auto& recent : state.recentSessions)
            {
                if (!recent.exists)
                    continue;
                const auto& shownName = recent.name.empty() ? recent.path : recent.name;
                addCommand(out, PaletteAction::OpenRecentSession,
                           i18n::tr("app.palette.openRecent", {{"name", std::string_view(shownName)}}));
                out.back().path = recent.path;
                out.back().alias = i18n::tr("app.palette.openRecent.alias");
            }
        }
        if (!sessionBusy && state.sessionRecovered && policy.isAllowed(RackCommand::RevertSession))
        {
            addCommand(out, PaletteAction::RevertSession, i18n::tr("app.palette.revert"));
            out.back().alias = i18n::tr("app.palette.revert.alias");
        }
        addCommand(out, PaletteAction::PairTablet, i18n::tr("app.palette.pairTablet")); // WS-037 (b)
        if (policy.isAllowed(RackCommand::RecallSnapshot) && !state.snapshots.empty())
        {
            addCommand(out, PaletteAction::SnapshotPrevious, i18n::tr("app.palette.cuePrevious"),
                       defaultHint(keys, KeyAction::SnapshotPrevious, mac));
            out.back().alias = i18n::tr("app.palette.cueStep.alias"); // WS-145: alias de búsqueda, no se muestra
            addCommand(out, PaletteAction::SnapshotNext, i18n::tr("app.palette.cueNext"),
                       defaultHint(keys, KeyAction::SnapshotNext, mac));
            out.back().alias = i18n::tr("app.palette.cueStep.alias"); // WS-145: alias de búsqueda, no se muestra
            for (const auto& snapshot : state.snapshots)
            {
                std::string hint;
                if (const auto chord = keys.chordOf(snapshot.id))
                    hint = keyChordLabel(*chord, mac);
                addCommand(out, PaletteAction::RecallSnapshot,
                           i18n::tr("app.palette.recallCue", {{"name", std::string_view(snapshot.name)}}),
                           std::move(hint), snapshot.id);
                out.back().alias = i18n::tr("app.palette.recallCue.alias");
            }
        }
    }

    int number = 0;
    for (const auto& channel : state.channels)
    {
        ++number;
        const auto numberText = std::to_string(number);
        addCommand(out, PaletteAction::GoToChannel,
                   channel.name.empty()
                       ? i18n::tr("app.palette.goToChannel", {{"number", std::string_view(numberText)}})
                       : i18n::tr("app.palette.goToChannel.named",
                                  {{"number", std::string_view(numberText)}, {"name", std::string_view(channel.name)}}),
                   {}, {}, channel.id);
    }
    return out;
}

std::vector<PaletteCommand> filterPaletteCommands(const std::vector<PaletteCommand>& commands, std::string_view query)
{
    // Palabras de la búsqueda
    std::vector<std::string> words;
    {
        const auto folded = foldSearchText(query);
        std::size_t i = 0;
        while (i < folded.size())
        {
            while (i < folded.size() && std::isspace(static_cast<unsigned char>(folded[i])))
                ++i;
            const auto start = i;
            while (i < folded.size() && !std::isspace(static_cast<unsigned char>(folded[i])))
                ++i;
            if (i > start)
                words.push_back(folded.substr(start, i - start));
        }
    }
    if (words.empty())
        return commands;

    struct Scored
    {
        int score;
        const PaletteCommand* command;
    };
    std::vector<Scored> found;
    for (const auto& command : commands)
    {
        const auto title = foldSearchText(command.title);
        const auto alias = foldSearchText(command.alias);
        int score = 0;
        bool all = true;
        for (const auto& word : words)
        {
            // Título primero; si la palabra no está en el título, se busca en el alias (WS-145).
            const auto& text = title.find(word) != std::string::npos ? title : alias;
            const auto at = text.find(word);
            if (at == std::string::npos)
            {
                all = false;
                break;
            }
            if (at == 0)
                score += 0;
            else if (!std::isalnum(static_cast<unsigned char>(text[at - 1])))
                score += 1;
            else
                score += 2;
        }
        if (all)
            found.push_back({score, &command});
    }
    std::stable_sort(found.begin(), found.end(), [](const Scored& a, const Scored& b) { return a.score < b.score; });
    std::vector<PaletteCommand> out;
    out.reserve(found.size());
    for (const auto& item : found)
        out.push_back(*item.command);
    return out;
}
} // namespace backlinedsp::ui
