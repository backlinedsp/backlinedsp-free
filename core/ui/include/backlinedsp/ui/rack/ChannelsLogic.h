#pragma once

// WS-114 (c), ADR-0012: modo Canales. Lógica pura (sin JUCE) de la lista de canales y buses y de la ficha del
// seleccionado: filas, textos del patch, paleta de color, validación del nombre, trim, orden, límites de la edición,
// qué se bloquea con SHOW y qué órdenes genera cada edición. La vista (`ChannelsView`) sólo pinta y ejecuta lo que
// esta lógica decide, igual que Mapping con `MappingLogic`.

#include "backlinedsp/ui/DesignTokens.h"
#include "backlinedsp/ui/rack/RackState.h"
#include "backlinedsp/ui/rack/RemoveLogic.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Subpestañas del modo Canales.
enum class ChannelsTab : std::uint8_t
{
    Channels, ///< lista + ficha
    Device    ///< dispositivo de audio, tasa, buffer, latencia, patch en matriz y diagnóstico (antes, la pantalla I/O)
};

/// «Canales» / «Dispositivo».
[[nodiscard]] std::string channelsTabLabel(ChannelsTab tab);

inline constexpr int kChannelNameMaxChars = 40; ///< caracteres (no bytes) del nombre de un canal
inline constexpr float kTrimStepDb = 0.5f;      ///< paso de los botones del trim

// ---- Qué se puede editar -------------------------------------------------------------------------------------------

/// Qué edita la ficha con el modo SHOW. Nombre, color, trim, mute y solo son control continuo o dato de presentación y
/// siguen operativos (el motor sólo bloquea `channel.set` con `in`/`out`, no con `name`/`color`/`gainDb`/`mute`); el
/// patch, el dispositivo y la estructura (añadir, quitar, mover) quedan bloqueados.
struct ChannelsRights
{
    bool name = true;
    bool colour = true;
    bool trim = true;
    bool muteSolo = true;
    bool patch = true;
    bool device = true;
    bool structure = true; ///< añadir, quitar y mover canales y buses
};
[[nodiscard]] ChannelsRights channelsRights(bool showMode) noexcept;

/// Aviso de la cabecera con SHOW activo («SHOW activo: ...»); vacío sin SHOW.
[[nodiscard]] std::string channelsShowText(bool showMode);

// ---- Lista ---------------------------------------------------------------------------------------------------------

/// Una fila de la lista de la izquierda.
struct ChannelsRow
{
    ChannelId id;
    int number = 0; ///< posición desde 1 (la del Rack)
    std::string name;
    std::uint32_t colourArgb = 0; ///< 0 = sin color
    bool bus = false;
    bool mute = false;
    bool solo = false;
    bool active = true;     ///< false = fuera del límite de la edición (no procesa)
    std::string patchText;  ///< «Ent 1 · Sal 1-2», «Bus · Sal 5-6»
    std::string accessible; ///< frase para lectores de pantalla

    friend bool operator==(const ChannelsRow&, const ChannelsRow&) = default;
};

/// Las filas, en el orden del Rack. Pura.
[[nodiscard]] std::vector<ChannelsRow> channelsRows(const RackState& state);

/// «1», «1-2», «1, 3», «1-3, 5». Ordena y no repite. Vacío si no hay ninguno.
[[nodiscard]] std::string portsText(const std::vector<int>& ports);
/// «Ent 1 · Sal 1-2»; «sin entrada» / «sin salida» si falta un lado; un bus: «Bus · Sal 5-6». Pura.
[[nodiscard]] std::string patchSummaryText(const ChannelView& channel);
/// WS-196: lo mismo con los canales físicos del dispositivo (< 0: no se sabe); lo que el dispositivo no tiene se
/// rotula, «Ent 3 (no disponible) · Sal 3 (no disponible)». Es el texto de las filas (`channelsRows`). Pura.
[[nodiscard]] std::string patchSummaryText(const ChannelView& channel, int inputsAvailable, int outputsAvailable);

/// «4 de 4 canales (Free)» / «7 canales»: lo que lleva la cabecera. Cuenta canales y buses.
[[nodiscard]] std::string channelsCountText(const RackState& state);

/// El canal que sigue seleccionado tras un cambio de estado: el mismo si existe; si no, el vecino indicado por
/// `previousIndex` (el que ocupaba su sitio, o el último) y, si no queda ninguno, `ChannelId{}`.
[[nodiscard]] ChannelId resolveSelection(const RackState& state, ChannelId current, int previousIndex);

// ---- Nombre --------------------------------------------------------------------------------------------------------

/// Quita espacios del principio y del final (también los de varios bytes comunes no; sólo ASCII).
[[nodiscard]] std::string normalizeChannelName(const std::string& raw);
/// Motivo por el que el nombre no vale; vacío = vale. Cuenta caracteres UTF-8, no bytes.
[[nodiscard]] std::string channelNameProblem(const std::string& raw);
/// Número de caracteres (puntos de código) de un texto UTF-8.
[[nodiscard]] int channelNameLength(const std::string& text);

// ---- Color ---------------------------------------------------------------------------------------------------------

/// Los 12 colores de canal que ofrece el tema.
[[nodiscard]] std::array<std::uint32_t, 12> channelPalette(ThemeMode mode);

struct ColourChoice
{
    int paletteIndex = -1; ///< 0..11 si es uno de los 12 del tema
    bool none = false;     ///< sin color (0)
    bool custom = false;   ///< color guardado fuera de la paleta del tema: se conserva tal cual (WS-116)

    friend bool operator==(const ColourChoice&, const ColourChoice&) = default;
};
/// Dónde cae un color guardado. Nunca lo reasigna: un color fuera de la paleta es «personalizado».
[[nodiscard]] ColourChoice classifyColour(std::uint32_t argb, ThemeMode mode) noexcept;
/// «#RRGGBB» en mayúsculas; vacío si `argb` es 0.
[[nodiscard]] std::string colourHex(std::uint32_t argb);
/// Acepta «#E0A030», «e0a030» y «#e0a». El resultado lleva alfa 0xFF. nullopt si no es un color.
[[nodiscard]] std::optional<std::uint32_t> parseColourText(const std::string& text);

// ---- Trim ----------------------------------------------------------------------------------------------------------

/// «+2,5 dB», «0,0 dB», «-3,0 dB» (coma decimal).
[[nodiscard]] std::string trimText(float db);
/// El trim tras pulsar `steps` pasos de `kTrimStepDb`, redondeado al paso y dentro de [kMinDb, kMaxDb].
[[nodiscard]] float steppedTrim(float current, int steps) noexcept;

// ---- Patch ---------------------------------------------------------------------------------------------------------

/// Un canal físico del dispositivo, tal como lo ofrece la ficha.
struct PortChoice
{
    int physical = 0;            ///< desde 1
    std::string label;           ///< «1  Input 1»
    bool assigned = false;       ///< este canal lo usa
    std::vector<int> sharedWith; ///< números (desde 1) de OTROS canales que usan el mismo canal físico

    friend bool operator==(const PortChoice&, const PortChoice&) = default;
};
/// Los canales físicos de entrada o salida del dispositivo actual con su estado para este canal. Vacío si no hay
/// dispositivo (o es un bus con `input`).
[[nodiscard]] std::vector<PortChoice> portChoices(const RackState& state, const ChannelView& channel, bool input);
/// Frase de la ficha cuando no hay canales físicos que ofrecer.
[[nodiscard]] std::string noPortsText(const RackState& state, bool input, bool bus);
/// «No se pudo cambiar la salida de «Bombo»: crearía un ciclo…»: el aviso de un rechazo tardío de patch u `outBus`
/// (WS-148, WS-166 a). Lo muestra la vista que esté a la vista (el Rack lo recibe siempre, esté o no abierta Canales).
[[nodiscard]] std::string patchRejectedText(const RackState& state, const PatchRejection& rejection);

/// WS-144: una opción del menú de patch (selector de Entrada o de Salida de la ficha): ninguna, un canal físico (mono)
/// o un par estéreo contiguo (1-2, 3-4…). Elegirla deja el patch del lado exactamente en `ports`.
struct PatchOption
{
    std::vector<int> ports;          ///< canales físicos (desde 1); vacío = «Sin entrada» / «Sin salida»
    std::string label;               ///< «Ent 1», «Ent 5-6», «Sal 1», «Sin entrada»
    std::string menuText;            ///< lo que muestra el menú: etiqueta, nombre del dispositivo y «en uso: …»
    bool current = false;            ///< es exactamente el patch actual del canal
    std::vector<std::string> usedBy; ///< nombres de OTROS canales que usan alguno de estos canales físicos
    /// WS-252 (c): alguna de estas salidas es de la escucha (auriculares): el motor rechaza mandar un canal ahí
    /// (`routing.listenOverlap`), así que el menú la marca «Escucha» y no deja elegirla. Sólo en el lado de salida.
    bool listen = false;

    friend bool operator==(const PatchOption&, const PatchOption&) = default;
};
/// Las opciones del menú: «Sin …», los mono 1..N y los pares 1-2, 3-4…; vacío si no hay dispositivo o es un bus con
/// `input`. Pura.
[[nodiscard]] std::vector<PatchOption> patchOptions(const RackState& state, const ChannelView& channel, bool input);
/// Texto del selector cerrado: «Ent 1», «Ent 5-6», «Ent 1, 3» (patch con varios sueltos, hecho en Dispositivo),
/// «Sin entrada». Pura.
[[nodiscard]] std::string patchSelectText(const ChannelView& channel, bool input);
/// WS-196: lo mismo con los canales físicos del dispositivo en ese lado (`available` < 0: no se sabe): un canal que el
/// dispositivo no tiene se rotula, «Ent 3 · no disponible», «Ent 1, 3 · 3 no disponible». Pura.
[[nodiscard]] std::string patchSelectText(const ChannelView& channel, bool input, int available);

/// WS-196: patch con el que nace un canal nuevo (`channel.add`). Entrada: la de número más bajo que el dispositivo
/// tenga y que ningún canal use; si no queda ninguna (o no hay dispositivo), sin entrada y `notice` lo dice. Salida: la
/// principal que usan los demás canales (la lista más repetida entre los canales de entrada cuyas salidas existen; a
/// igualdad, la del primero); sin ninguna, el par 1-2 (la 1 si el dispositivo sólo tiene una; ninguna si no tiene
/// salidas). Nunca «la del mismo número que el canal» (lo que daba in [3] / out [3] en un dispositivo 2×2). Pura.
struct NewChannelPatch
{
    std::vector<int> in;
    std::vector<int> out;
    std::string notice; ///< «Canal creado sin entrada: el dispositivo no tiene más»; vacío si tiene entrada

    friend bool operator==(const NewChannelPatch&, const NewChannelPatch&) = default;
};
[[nodiscard]] NewChannelPatch newChannelPatch(const RackState& state);

// ---- Orden ---------------------------------------------------------------------------------------------------------

/// Estado de los controles de orden (subir/bajar). `supported` = la fuente tiene `channel.move`.
struct MovePlan
{
    bool supported = false;
    bool canUp = false;
    bool canDown = false;
    int upIndex = 0;    ///< índice destino de «Subir»
    int downIndex = 0;  ///< índice destino de «Bajar»
    std::string reason; ///< por qué está atenuado (vacío = operativo)

    [[nodiscard]] bool enabled() const noexcept
    {
        return reason.empty();
    }
    friend bool operator==(const MovePlan&, const MovePlan&) = default;
};
/// Motivo cuando la fuente aún no ordena canales: «Mover canales llegará en una versión posterior».
[[nodiscard]] std::string moveUnsupportedText();
[[nodiscard]] MovePlan planMove(const RackState& state, ChannelId channel, bool supported);

// ---- Añadir y quitar -----------------------------------------------------------------------------------------------

enum class AddBlock : std::uint8_t
{
    None,
    ShowMode,
    LimitReached
};
struct AddPlan
{
    bool bus = false;
    AddBlock block = AddBlock::None;
    std::string name;   ///< nombre propuesto, libre: «Canal 5», «Bus 6»
    std::string reason; ///< vacío = se puede
    [[nodiscard]] bool allowed() const noexcept
    {
        return block == AddBlock::None;
    }
};
[[nodiscard]] AddPlan planAdd(const RackState& state, bool bus);

/// Texto del panel de confirmación de «Quitar»: el título del plan de WS-090 y, si no se lleva nada, una frase corta.
[[nodiscard]] std::string removeConfirmText(const RemovePlan& plan);

// ---- Órdenes -------------------------------------------------------------------------------------------------------

/// Una orden hacia `IRackSource`, como dato: la lógica decide, la vista la ejecuta con `applyChannelOp`.
struct ChannelOp
{
    enum class Kind : std::uint8_t
    {
        Rename,    ///< `renameChannel(channel, text)`
        SetColour, ///< `setChannelColour(channel, colour)`
        SetTrim,   ///< `setTrimDb(channel, db)`
        SetMute,   ///< `setMute(channel, flag)`
        SetSolo,   ///< `setSolo(channel, flag)`
        PatchIn,   ///< `setPatchInput(channel, port, flag)`
        PatchOut,  ///< `setPatchOutput(channel, port, flag)`
        SetPatch,  ///< WS-148: `setChannelPatch(channel, flag = entrada, ports)`
        Move,      ///< `moveChannel(channel, index)`
        Add,       ///< `addChannel(text)`
        AddBus,    ///< `addBus(text, 2)`
        Remove     ///< `removeChannel(channel)`
    };
    Kind kind = Kind::Rename;
    ChannelId channel;
    std::string text;
    std::uint32_t colour = 0;
    float db = 0.0f;
    bool flag = false;
    int port = 0;           ///< canal físico (desde 1)
    int index = 0;          ///< Move: índice destino
    std::vector<int> ports; ///< SetPatch: lista completa del lado (`flag` = true es la entrada)
    std::string notice;     ///< WS-196: Add: aviso en lugar de «Canal añadido» (el canal nace sin entrada)

    friend bool operator==(const ChannelOp&, const ChannelOp&) = default;
};

/// Renombrar. Vacío si el nombre no vale o no cambia. Pura.
[[nodiscard]] std::vector<ChannelOp> opsToRename(const RackState& state, ChannelId channel, const std::string& name);
/// Cambiar el color. Vacío si el canal no existe, el color es 0 o no cambia. Pura.
[[nodiscard]] std::vector<ChannelOp> opsToSetColour(const RackState& state, ChannelId channel, std::uint32_t argb);
/// Mover el trim `steps` pasos. Vacío si no cambia (ya está en el tope). Pura.
[[nodiscard]] std::vector<ChannelOp> opsToStepTrim(const RackState& state, ChannelId channel, int steps);
/// Trim a un valor dado (dentro de [kMinDb, kMaxDb]). Vacío si ya está o el canal no existe. Pura.
[[nodiscard]] std::vector<ChannelOp> opsToSetTrim(const RackState& state, ChannelId channel, float db);
/// Trim a 0 dB. Vacío si ya está. Pura.
[[nodiscard]] std::vector<ChannelOp> opsToResetTrim(const RackState& state, ChannelId channel);
[[nodiscard]] std::vector<ChannelOp> opsToToggleMute(const RackState& state, ChannelId channel);
[[nodiscard]] std::vector<ChannelOp> opsToToggleSolo(const RackState& state, ChannelId channel);
/// Asignar o quitar un canal físico (alterna). Vacío si el canal no existe. Pura.
[[nodiscard]] std::vector<ChannelOp> opsToTogglePort(const RackState& state, ChannelId channel, bool input,
                                                     int physical);
/// WS-144 / WS-148: dejar el patch de un lado exactamente en `ports` con UNA orden `SetPatch` (lista ordenada y sin
/// repetidos ni puertos < 1). Vacío si ya está así (salvo `force`: con una orden aún en vuelo «ya está así» puede
/// dejar de ser verdad cuando llegue), el canal no existe o es un bus con `input`. Pura.
[[nodiscard]] std::vector<ChannelOp> opsToSetPatch(const RackState& state, ChannelId channel, bool input,
                                                   const std::vector<int>& ports, bool force = false);
/// Subir (`delta` -1) o bajar (+1). Vacío si ya está en el extremo. Pura.
[[nodiscard]] std::vector<ChannelOp> opsToMove(const RackState& state, ChannelId channel, int delta);
/// Añadir un canal o un bus con el nombre propuesto por `planAdd` (o el dado, si no está vacío y vale). Vacío si
/// no se puede añadir.
[[nodiscard]] std::vector<ChannelOp> opsToAdd(const RackState& state, bool bus, const std::string& name = {});
[[nodiscard]] std::vector<ChannelOp> opsToRemove(const RackState& state, ChannelId channel);

/// Ejecuta una orden contra la fuente. El resultado es el de la fuente.
[[nodiscard]] CommandResult applyChannelOp(IRackSource& source, const ChannelOp& op);
/// Texto de confirmación («Canal renombrado») para el aviso tras ejecutar la orden con éxito. Vacío = sin aviso
/// (WS-239: el Solo; su botón ya enseña el estado).
[[nodiscard]] std::string channelOpDoneText(const ChannelOp& op);
} // namespace backlinedsp::ui
