#include "backlinedsp/ui/rack/KeyMap.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"

#include <algorithm>
#include <array>
#include <cctype>

namespace backlinedsp::ui
{
namespace
{
std::string lower(std::string_view text)
{
    std::string out(text);
    for (auto& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string_view trim(std::string_view text)
{
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())))
        text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())))
        text.remove_suffix(1);
    return text;
}

struct NamedKey
{
    const char* name; ///< en minúsculas
    Key key;
};

constexpr std::array<NamedKey, 28> kNamedKeys{{
    {"pageup", Key::PageUp},   {"pgup", Key::PageUp},    {"pagedown", Key::PageDown}, {"pgdn", Key::PageDown},
    {"pgdown", Key::PageDown}, {"esc", Key::Escape},     {"escape", Key::Escape},     {"space", Key::Space},
    {"enter", Key::Enter},     {"return", Key::Enter},   {"tab", Key::Tab},           {"backspace", Key::Backspace},
    {"delete", Key::Delete},   {"del", Key::Delete},     {"left", Key::Left},         {"right", Key::Right},
    {"up", Key::Up},           {"down", Key::Down},      {"home", Key::Home},         {"end", Key::End},
    {"[", Key::LeftBracket},   {"]", Key::RightBracket}, {",", Key::Comma},           {"comma", Key::Comma},
    {".", Key::Period},        {"period", Key::Period},  {"/", Key::Slash},           {"slash", Key::Slash},
}};

Key keyFromName(const std::string& name)
{
    if (name.size() == 1)
    {
        const char c = name[0];
        if (c >= '0' && c <= '9')
            return digitKey(c - '0');
        if (c >= 'a' && c <= 'z')
            return letterKey(static_cast<char>(c - 'a' + 'A'));
    }
    if (name.size() >= 2 && name.size() <= 3 && name[0] == 'f')
    {
        int n = 0;
        for (std::size_t i = 1; i < name.size(); ++i)
        {
            if (!std::isdigit(static_cast<unsigned char>(name[i])))
                return Key::None;
            n = n * 10 + (name[i] - '0');
        }
        return functionKey(n);
    }
    for (const auto& named : kNamedKeys)
        if (name == named.name)
            return named.key;
    return Key::None;
}

const char* canonicalName(Key key)
{
    switch (key)
    {
    case Key::PageUp:
        return "PageUp";
    case Key::PageDown:
        return "PageDown";
    case Key::Escape:
        return "Escape";
    case Key::Space:
        return "Space";
    case Key::Enter:
        return "Enter";
    case Key::Tab:
        return "Tab";
    case Key::Backspace:
        return "Backspace";
    case Key::Delete:
        return "Delete";
    case Key::Left:
        return "Left";
    case Key::Right:
        return "Right";
    case Key::Up:
        return "Up";
    case Key::Down:
        return "Down";
    case Key::Home:
        return "Home";
    case Key::End:
        return "End";
    case Key::LeftBracket:
        return "[";
    case Key::RightBracket:
        return "]";
    case Key::Comma:
        return ",";
    case Key::Period:
        return ".";
    case Key::Slash:
        return "/";
    default:
        return "";
    }
}

std::string keyName(Key key)
{
    if (isFunctionKey(key))
        return "F" + std::to_string(static_cast<int>(key) - static_cast<int>(Key::F1) + 1);
    if (isDigitKey(key))
        return std::string(1, static_cast<char>('0' + (static_cast<int>(key) - static_cast<int>(Key::Digit0))));
    if (isLetterKey(key))
        return std::string(1, static_cast<char>('A' + (static_cast<int>(key) - static_cast<int>(Key::A))));
    return canonicalName(key);
}
} // namespace

std::optional<KeyChord> parseKeyChord(std::string_view text)
{
    text = trim(text);
    if (text.empty())
        return std::nullopt;

    KeyChord chord;
    bool seenPrimary = false, seenShift = false, seenAlt = false;
    std::size_t start = 0;
    while (start <= text.size())
    {
        const auto plus = text.find('+', start);
        const auto end = plus == std::string_view::npos ? text.size() : plus;
        const auto token = lower(trim(text.substr(start, end - start)));
        if (token.empty())
            return std::nullopt; // "ctrl+", "+F1", "ctrl++F1"
        if (token == "ctrl" || token == "control" || token == "cmd" || token == "command" || token == "meta" ||
            token == "primary")
        {
            if (seenPrimary)
                return std::nullopt;
            seenPrimary = chord.primary = true;
        }
        else if (token == "shift")
        {
            if (seenShift)
                return std::nullopt;
            seenShift = chord.shift = true;
        }
        else if (token == "alt" || token == "option" || token == "opt")
        {
            if (seenAlt)
                return std::nullopt;
            seenAlt = chord.alt = true;
        }
        else
        {
            const Key key = keyFromName(token);
            if (key == Key::None || chord.key != Key::None)
                return std::nullopt; // tecla desconocida o dos teclas
            chord.key = key;
        }
        if (plus == std::string_view::npos)
            break;
        start = plus + 1;
    }
    if (!chord.valid())
        return std::nullopt;
    return chord;
}

std::string formatKeyChord(const KeyChord& chord)
{
    if (!chord.valid())
        return {};
    std::string out;
    if (chord.primary)
        out += "ctrl+";
    if (chord.alt)
        out += "alt+";
    if (chord.shift)
        out += "shift+";
    return out + keyName(chord.key);
}

std::string keyChordLabel(const KeyChord& chord, bool mac)
{
    if (!chord.valid())
        return {};
    std::string out;
    if (chord.primary)
        out += mac ? "Cmd+" : "Ctrl+";
    if (chord.alt)
        out += mac ? "Option+" : "Alt+";
    if (chord.shift)
        out += "Shift+";
    return out + keyName(chord.key);
}

bool isTextEditingChord(const KeyChord& chord) noexcept
{
    if (!chord.valid() || chord.primary || chord.alt || isFunctionKey(chord.key) || chord.key == Key::Escape)
        return false;
    return true;
}

bool isReservedChord(const KeyChord& chord) noexcept
{
    if (chord.key == Key::Escape)
        return true;
    if (!chord.primary || chord.alt)
        return false;
    if (chord.shift) // WS-249 (b), S4: Ctrl/Cmd+Mayús+S (Guardar como…)
        return chord.key == letterKey('S');
    return chord.key == letterKey('K') || chord.key == letterKey('S') || chord.key == letterKey('N') ||
           chord.key == letterKey('O'); // WS-249 (b), S4: Nueva y Abrir
}

KeyMap KeyMap::defaults()
{
    KeyMap map;
    const auto plain = [](Key k) { return KeyChord{k, false, false, false}; };
    const auto primary = [](Key k) { return KeyChord{k, true, false, false}; };
    map.bindings_ = {
        {plain(Key::PageUp), KeyAction::SnapshotPrevious},
        {plain(Key::LeftBracket), KeyAction::SnapshotPrevious},
        {plain(Key::PageDown), KeyAction::SnapshotNext},
        {plain(Key::RightBracket), KeyAction::SnapshotNext},
        {primary(letterKey('K')), KeyAction::OpenPalette},
        {primary(letterKey('S')), KeyAction::SaveSession},
        {primary(letterKey('N')), KeyAction::NewSession},  // WS-249 (b), S4
        {primary(letterKey('O')), KeyAction::OpenSession}, // WS-249 (b), S4
        {KeyChord{letterKey('S'), true, true, false}, KeyAction::SaveSessionAs},
        {plain(Key::Escape), KeyAction::Escape},
        {primary(Key::Space), KeyAction::Panic}, // WS-050 (b)
        // WS-114 (b), ADR-0012 decisión 4: dígitos 1 a 5 en el orden de la franja de modos (WS-227: la 6 ya no hace
        // nada).
        {plain(digitKey(1)), KeyAction::ShowRack},
        {plain(digitKey(2)), KeyAction::ShowChain},
        {plain(digitKey(3)), KeyAction::ShowCues},
        {plain(digitKey(4)), KeyAction::ShowChannels},
        {plain(digitKey(5)), KeyAction::ShowMapping},
        {primary(Key::Comma), KeyAction::OpenSettings},
    };
    return map;
}

void KeyMap::setPanicChord(const KeyChord& chord)
{
    if (!chord.valid())
        return;
    for (auto& binding : bindings_)
        if (binding.action == KeyAction::Panic)
        {
            binding.chord = chord;
            return;
        }
    bindings_.push_back({chord, KeyAction::Panic});
}

KeyChord KeyMap::panicChord() const
{
    for (const auto& binding : bindings_)
        if (binding.action == KeyAction::Panic)
            return binding.chord;
    return {};
}

void KeyMap::setSnapshotKeys(const std::vector<SnapshotKey>& snapshots)
{
    triggers_.clear();
    conflicts_.clear();
    rejected_.clear();
    for (const auto& snapshot : snapshots)
    {
        if (trim(snapshot.keyTrigger).empty())
            continue;
        const auto chord = parseKeyChord(snapshot.keyTrigger);
        if (!chord)
        {
            rejected_.push_back({snapshot.id, snapshot.name, snapshot.keyTrigger, false});
            continue;
        }
        if (isReservedChord(*chord) || *chord == panicChord())
        {
            rejected_.push_back({snapshot.id, snapshot.name, snapshot.keyTrigger, true});
            continue;
        }
        const auto same =
            std::find_if(triggers_.begin(), triggers_.end(), [&](const Trigger& t) { return t.chord == *chord; });
        if (same != triggers_.end())
        {
            std::string winnerName;
            for (const auto& other : snapshots)
                if (other.id == same->snapshot)
                    winnerName = other.name;
            conflicts_.push_back({*chord, same->snapshot, snapshot.id, winnerName, snapshot.name});
            continue;
        }
        triggers_.push_back({*chord, snapshot.id});
    }
}

KeyResolution KeyMap::resolve(const KeyChord& chord, const KeyContext& context) const
{
    KeyResolution out;
    if (!chord.valid())
        return out;
    // Con un campo de texto con foco, lo que escribe o edita es suyo.
    if (context.textFocus && isTextEditingChord(chord))
        return out;

    const auto trigger =
        std::find_if(triggers_.begin(), triggers_.end(), [&](const Trigger& t) { return t.chord == chord; });
    if (trigger != triggers_.end())
    {
        out.action = KeyAction::RecallSnapshot;
        out.snapshot = trigger->snapshot;
    }
    else
    {
        const auto binding =
            std::find_if(bindings_.begin(), bindings_.end(), [&](const Binding& b) { return b.chord == chord; });
        if (binding == bindings_.end())
            return out;
        out.action = binding->action;
    }

    const ShowModePolicy policy(context.showMode);
    switch (out.action)
    {
    case KeyAction::ShowRack:
    case KeyAction::ShowChain:
    case KeyAction::ShowCues:
    case KeyAction::ShowIo:
    case KeyAction::ShowChannels:
    case KeyAction::ShowMapping:
    case KeyAction::OpenSettings:
        // WS-114 (b), ADR-0012 decisión 5: con SHOW todos los modos son accesibles; lo que SHOW bloquea es el contenido
        // (ShowModePolicy), no la navegación. Las teclas de modo valen siempre.
        break;
    case KeyAction::RecallSnapshot:
    case KeyAction::SnapshotPrevious:
    case KeyAction::SnapshotNext:
        if (!policy.isAllowed(RackCommand::RecallSnapshot))
            out.blocked = KeyBlock::ShowMode;
        else if (!context.connected)
            out.blocked = KeyBlock::Disconnected;
        else if (out.action != KeyAction::RecallSnapshot && !context.hasSnapshots)
            out.blocked = KeyBlock::NoSnapshots;
        break;
    case KeyAction::SaveSession:
    case KeyAction::SaveSessionAs: // WS-249 (b): Guardar como… vale con SHOW, como Guardar
    case KeyAction::Panic:         // WS-050 (b): operativo con el modo SHOW activo; sin motor no hay a quién mandarlo
        if (!context.connected)
            out.blocked = KeyBlock::Disconnected;
        break;
    case KeyAction::NewSession: // WS-249 (b), S4: con SHOW no hacen nada (el motor ya rechaza session.new y .load)
    case KeyAction::OpenSession:
        if (context.showMode)
            out.blocked = KeyBlock::ShowMode;
        else if (!context.connected)
            out.blocked = KeyBlock::Disconnected;
        break;
    case KeyAction::OpenPalette:
    case KeyAction::Escape:
    case KeyAction::None:
        break;
    }
    return out;
}

std::optional<KeyChord> KeyMap::chordOf(SnapshotId id) const
{
    for (const auto& t : triggers_)
        if (t.snapshot == id)
            return t.chord;
    return std::nullopt;
}

bool KeyMap::hasReservedRejection() const noexcept
{
    return std::any_of(rejected_.begin(), rejected_.end(), [](const KeyRejected& r) { return r.reserved; });
}

std::string KeyMap::warningText() const
{
    std::string out;
    const auto add = [&](const std::string& line)
    {
        if (!out.empty())
            out += ' ';
        out += line;
    };
    for (const auto& c : conflicts_)
    {
        const auto chord = keyChordLabel(c.chord);
        add(i18n::tr("app.shell.keyWarn.duplicate", {{"key", std::string_view(chord)},
                                                     {"winner", std::string_view(c.winnerName)},
                                                     {"ignored", std::string_view(c.ignoredName)}}));
    }
    for (const auto& r : rejected_)
        add(i18n::tr(r.reserved ? "app.shell.keyWarn.reserved" : "app.shell.keyWarn.invalid",
                     {{"text", std::string_view(r.text)}, {"name", std::string_view(r.name)}}));
    return out;
}
} // namespace backlinedsp::ui
