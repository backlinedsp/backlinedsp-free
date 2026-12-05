#pragma once

// Mapa de teclas de la app (WS-059): teclas por defecto, intérprete del texto de `Snapshot::keyTrigger` ("F1",
// "ctrl+1", "shift+F5") y resolución de una pulsación a una acción según el contexto (modo SHOW, foco en un campo de
// texto, enlace con el motor). Datos puros, sin JUCE: la ventana traduce su `juce::KeyPress` a un `KeyChord`
// (backlinedsp/ui/KeyBridge.h) y este módulo decide. Probado con pulsaciones construidas en código, nunca con entrada
// simulada del sistema.

#include "backlinedsp/Ids.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::ui
{
/// Tecla sin modificadores. Los rangos son contiguos para poder construir F1..F12, 0..9 y A..Z.
enum class Key : std::uint8_t
{
    None = 0,
    F1 = 1, // F1..F12 = 1..12
    F12 = 12,
    Digit0 = 20, // 0..9 = 20..29
    Digit9 = 29,
    A = 40, // A..Z = 40..65
    Z = 65,
    PageUp = 70,
    PageDown,
    Escape,
    Space,
    Enter,
    Tab,
    Backspace,
    Delete,
    Left,
    Right,
    Up,
    Down,
    Home,
    End,
    LeftBracket,
    RightBracket,
    Comma,
    Period,
    Slash
};

[[nodiscard]] constexpr Key functionKey(int n) noexcept
{
    return n >= 1 && n <= 12 ? static_cast<Key>(static_cast<int>(Key::F1) + n - 1) : Key::None;
}
[[nodiscard]] constexpr Key digitKey(int n) noexcept
{
    return n >= 0 && n <= 9 ? static_cast<Key>(static_cast<int>(Key::Digit0) + n) : Key::None;
}
[[nodiscard]] constexpr Key letterKey(char upperCase) noexcept
{
    return upperCase >= 'A' && upperCase <= 'Z' ? static_cast<Key>(static_cast<int>(Key::A) + (upperCase - 'A'))
                                                : Key::None;
}
[[nodiscard]] constexpr bool isFunctionKey(Key k) noexcept
{
    return k >= Key::F1 && k <= Key::F12;
}
[[nodiscard]] constexpr bool isDigitKey(Key k) noexcept
{
    return k >= Key::Digit0 && k <= Key::Digit9;
}
[[nodiscard]] constexpr bool isLetterKey(Key k) noexcept
{
    return k >= Key::A && k <= Key::Z;
}

/// Tecla + modificadores. `primary` = Ctrl en Windows/Linux y Cmd en macOS (el texto "ctrl", "cmd" y "meta" lo
/// activan por igual: una sesión guardada en un sistema se lee en el otro).
struct KeyChord
{
    Key key = Key::None;
    bool primary = false;
    bool shift = false;
    bool alt = false;

    [[nodiscard]] constexpr bool valid() const noexcept
    {
        return key != Key::None;
    }
    [[nodiscard]] constexpr bool hasModifier() const noexcept
    {
        return primary || shift || alt;
    }
    friend constexpr bool operator==(const KeyChord&, const KeyChord&) = default;
};

/// Interpreta "F1", "ctrl+1", "Shift+F5", "cmd+k", "PageUp", "[", "ctrl+alt+shift+Z". Insensible a mayúsculas y a
/// espacios alrededor del "+". nullopt si el texto está vacío, repite un modificador, no trae tecla o trae dos.
[[nodiscard]] std::optional<KeyChord> parseKeyChord(std::string_view text);

/// Forma canónica que se guarda en la sesión: "ctrl+alt+shift+" + tecla ("F5", "1", "K", "PageUp", "["). Round-trip
/// con parseKeyChord. Vacía si el chord no es válido.
[[nodiscard]] std::string formatKeyChord(const KeyChord& chord);

/// Texto para mostrar al usuario: "Ctrl+K" (o "Cmd+K" en macOS), "Shift+F5".
[[nodiscard]] std::string keyChordLabel(const KeyChord& chord, bool mac = false);

/// ¿Escribe texto (letra, dígito, signo, espacio) o edita (cursor, borrar, intro)? Con un campo de texto con foco esas
/// teclas son suyas. Las teclas de función y las combinaciones con Ctrl/Cmd/Alt no escriben.
[[nodiscard]] bool isTextEditingChord(const KeyChord& chord) noexcept;

enum class KeyAction : std::uint8_t
{
    None,
    SnapshotPrevious,
    SnapshotNext,
    RecallSnapshot, ///< `KeyResolution::snapshot` lleva cuál
    OpenPalette,
    SaveSession,
    Escape,   ///< cierra el panel que esté abierto
    ShowRack, ///< WS-114 (b): teclas 1 a 5 = Rack, Cadena, Cues, Canales, Mapping (fuera de un campo de texto)
    ShowChain,
    ShowCues, ///< antes `ShowSnapshots`: «Cues» es el nombre del modo (ADR-0012)
    ShowIo,   ///< sin tecla por defecto desde WS-114 (b): Canales › Dispositivo (antes pantalla I/O) se abre desde la
              ///< salida o la paleta
    Panic,    ///< WS-050 (b): botón de pánico (Ctrl/Cmd+Espacio por defecto); también en modo SHOW
    ShowChannels, ///< WS-114 (b)/(c): modo Canales (tecla 4)
    ShowMapping,  ///< WS-114 (b)/(d): modo Mapping (tecla 5)
    OpenSettings, ///< WS-114 (b): Ctrl/Cmd+, abre Ajustes
    NewSession,   ///< WS-249 (b), S4: Ctrl/Cmd+N (con SHOW no hace nada)
    OpenSession,  ///< WS-249 (b), S4: Ctrl/Cmd+O (con SHOW no hace nada)
    SaveSessionAs ///< WS-249 (b), S4: Ctrl/Cmd+Mayús+S
};

/// Por qué una pulsación con acción no se ejecuta (la shell puede avisarlo).
enum class KeyBlock : std::uint8_t
{
    None,
    ShowMode,     ///< el modo SHOW desactiva esta tecla
    Disconnected, ///< sin enlace con el motor: no hay a quién mandar el comando
    NoSnapshots   ///< anterior/siguiente sin snapshots
};

/// `textFocus`: un campo de texto tiene el foco. Las teclas que escriben o editan (isTextEditingChord) son suyas y la
/// resolución devuelve KeyAction::None; las demás (F1..F12, Ctrl/Cmd+K...) siguen valiendo.
struct KeyContext
{
    bool showMode = false;
    bool textFocus = false;
    bool connected = true;
    bool hasSnapshots = true;
};

struct KeyResolution
{
    KeyAction action = KeyAction::None; ///< None = la tecla no es nuestra (sigue su camino)
    KeyBlock blocked = KeyBlock::None;  ///< != None: era nuestra pero hoy no se ejecuta
    SnapshotId snapshot;                ///< para RecallSnapshot

    /// La pulsación se da por consumida (ejecutada o bloqueada con motivo); false = que la siga otro componente.
    [[nodiscard]] bool consumed() const noexcept
    {
        return action != KeyAction::None;
    }
    [[nodiscard]] bool run() const noexcept
    {
        return action != KeyAction::None && blocked == KeyBlock::None;
    }
};

/// Un snapshot con su `keyTrigger` tal como lo guarda la sesión (puede estar vacío).
struct SnapshotKey
{
    SnapshotId id;
    std::string name;
    std::string keyTrigger;
};

/// Dos snapshots con la misma tecla: gana el primero de la lista, el otro no dispara nada.
struct KeyConflict
{
    KeyChord chord;
    SnapshotId winner;
    SnapshotId ignored;
    std::string winnerName, ignoredName;
    friend bool operator==(const KeyConflict&, const KeyConflict&) = default;
};

/// Un `keyTrigger` que no se pudo usar: texto ilegible o una tecla reservada de la app.
struct KeyRejected
{
    SnapshotId snapshot;
    std::string name;
    std::string text;
    bool reserved = false; ///< true: es una tecla reservada de la app (Ctrl/Cmd+K, +S, +N, +O, +Mayús+S o Esc); false:
                           ///< no se entiende
    friend bool operator==(const KeyRejected&, const KeyRejected&) = default;
};

/// ¿Es una tecla reservada de la app (no se puede asignar a un snapshot)? Ctrl/Cmd+K, +S, +N, +O, +Mayús+S y Esc
/// (las tres de sesión, desde WS-249 b).
[[nodiscard]] bool isReservedChord(const KeyChord& chord) noexcept;

class KeyMap
{
public:
    struct Binding
    {
        KeyChord chord;
        KeyAction action = KeyAction::None;
    };

    /// Teclas por defecto: PageUp / [ = snapshot anterior, PageDown / ] = siguiente, Ctrl/Cmd+K paleta, Ctrl/Cmd+S
    /// guardar, Esc cierra paneles, 1..5 = Rack, Cadena, Cues, Canales, Mapping (WS-114 b), Ctrl/Cmd+, =
    /// Ajustes.
    static KeyMap defaults();

    /// Sustituye los disparadores de snapshot (los de la sesión). Recalcula conflictos y rechazos.
    void setSnapshotKeys(const std::vector<SnapshotKey>& snapshots);

    /// WS-050 (b): tecla del pánico (por defecto Ctrl/Cmd+Espacio). Sustituye a la anterior; un `keyTrigger` de
    /// snapshot no puede usar la tecla vigente del pánico (queda rechazada como reservada). Un chord inválido se
    /// ignora.
    void setPanicChord(const KeyChord& chord);
    [[nodiscard]] KeyChord panicChord() const;

    /// Qué hace una pulsación en este contexto. Un disparador de snapshot gana a una tecla por defecto que no sea
    /// reservada (Ctrl/Cmd+K, Ctrl/Cmd+S, Esc). Pura.
    [[nodiscard]] KeyResolution resolve(const KeyChord& chord, const KeyContext& context) const;

    [[nodiscard]] const std::vector<Binding>& bindings() const noexcept
    {
        return bindings_;
    }
    [[nodiscard]] const std::vector<KeyConflict>& conflicts() const noexcept
    {
        return conflicts_;
    }
    [[nodiscard]] const std::vector<KeyRejected>& rejected() const noexcept
    {
        return rejected_;
    }
    /// Tecla (ya interpretada) del snapshot, si tiene una utilizable.
    [[nodiscard]] std::optional<KeyChord> chordOf(SnapshotId id) const;

    /// Aviso para el usuario con conflictos y rechazos; vacío si no hay ninguno. Una línea, sin saltos.
    [[nodiscard]] std::string warningText() const;

    /// WS-249 (b), S4: ¿algún cue perdió su tecla por ser una de las reservadas?
    [[nodiscard]] bool hasReservedRejection() const noexcept;

private:
    struct Trigger
    {
        KeyChord chord;
        SnapshotId snapshot;
    };
    std::vector<Binding> bindings_;
    std::vector<Trigger> triggers_;
    std::vector<KeyConflict> conflicts_;
    std::vector<KeyRejected> rejected_;
};
} // namespace backlinedsp::ui
