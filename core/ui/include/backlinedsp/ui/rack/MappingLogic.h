#pragma once

// WS-114 (d), ADR-0012: lógica pura (sin JUCE) del modo Mapping, la tabla única de lo que dispara cosas. Une en filas
// lo que antes estaba repartido: el Program Change de cada snapshot (`trigger.midi` y bindings `recallSnapshot`), la
// tecla de cada snapshot (`keyTrigger`), el Pánico, los bindings del control externo (CC, nota o PC hacia parámetro,
// bypass, mute o paso de snapshot) y las direcciones OSC. Decide qué filas hay, qué dicen, cuáles se pueden aprender,
// quitar o editar, qué órdenes genera cada edición y qué hace el modo SHOW. Probada sin ventanas.

#include "backlinedsp/ui/rack/RackState.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
// ---- Fuentes y acciones --------------------------------------------------------------------------------------------

/// Columna «Fuente». Remoto = OSC (las direcciones `/ws/...`; el tablet no dispara nada por aquí).
enum class MapSource : std::uint8_t
{
    ProgramChange,
    ControlChange,
    Note,
    Key,
    Remote
};
inline constexpr int kMapSourceCount = 5;

/// «Program Change», «CC», «Nota», «Tecla», «Remoto». Pura.
[[nodiscard]] std::string mapSourceLabel(MapSource source);
/// Rótulo corto del filtro: «PC», «CC», «Nota», «Tecla», «Remoto». Pura.
[[nodiscard]] std::string mapSourceChip(MapSource source);
[[nodiscard]] MapSource mapSourceOf(MidiSourceKind kind) noexcept;

/// Columna «Acción». `Fader` (`setGain`) no existe en el motor: queda para la 1.1 y sólo aparece deshabilitada.
enum class MapAction : std::uint8_t
{
    RecallSnapshot,
    NextSnapshot,
    PreviousSnapshot,
    Panic,
    Param,
    Bypass,
    Mute,
    Fader
};

/// «Recuperar snapshot», «Siguiente snapshot», «Anterior snapshot», «Pánico», «Parámetro de plugin», «Bypass de
/// plugin», «Mute de canal», «Fader de canal». Pura.
[[nodiscard]] std::string mapActionLabel(MapAction action);
[[nodiscard]] MapAction mapActionOf(const ControlAction& action) noexcept;

// ---- Validación ----------------------------------------------------------------------------------------------------

/// Canal 0 (omni) o 1-16, número 0-127 y banco sólo en Program Change (0-16383). Pura.
[[nodiscard]] bool isValidMidiSource(const MidiSource& source) noexcept;
/// Los campos que importan a `kind` son coherentes: ids válidos, paso ±1, `min` y `max` finitos en 0..1. Pura.
[[nodiscard]] bool isValidBindingAction(const ControlAction& action) noexcept;

// ---- Filas ---------------------------------------------------------------------------------------------------------

/// Una fila de la tabla. Una fila es una fuente: un snapshot con Program Change y tecla da dos filas.
struct MappingRow
{
    enum class Kind : std::uint8_t
    {
        SnapshotMidi, ///< el Program Change propio del snapshot (`trigger.midi`) o su hueco «Sin asignar»
        SnapshotKey,  ///< la tecla del snapshot (`keyTrigger`) o su hueco «Sin asignar»
        Panic,        ///< un binding de pánico, o el hueco «Sin asignar» (id «panic»)
        Binding,      ///< un binding del control externo (`control.map.bindings`)
        Osc           ///< dirección OSC fija: sólo informa
    };
    Kind kind = Kind::Binding;
    std::string id; ///< estable mientras la fila exista: «sn2:pc», «sn2:key», «panic», «bd5», «osc:recall»…
    MapSource source = MapSource::ProgramChange;
    MapAction action = MapAction::RecallSnapshot;
    std::string sourceText;  ///< «Program Change»
    std::string detail;      ///< «PC 5 · canal 1», «Ctrl+1», «OSC UDP 9000 · /ws/snapshot/recall»
    std::string actionText;  ///< «Recuperar snapshot»
    std::string target;      ///< «3 · Intro», «2 · Voz › TDR Nova › Gain», «2 · Voz»
    std::string options;     ///< «0 % a 100 %, invertido» o el modo de un CC sobre bypass/mute
    std::string lastValue;   ///< último valor recibido por este origen (CC o nota); vacío = ninguno
    bool assigned = false;   ///< false = hueco «Sin asignar»
    bool learning = false;   ///< la fila espera el próximo mensaje MIDI
    bool capturing = false;  ///< la fila de tecla espera una pulsación
    bool broken = false;     ///< el destino ya no existe (snapshot, plugin o canal borrado)
    bool readOnly = false;   ///< sólo informa (OSC)
    bool hasOptions = false; ///< `min`/`max`/`inverted` editables (parámetro)
    std::uint32_t bindingId = 0;
    SnapshotId snapshot;
    ChannelId channel; ///< canal al que pertenece el objetivo (parámetro, bypass o mute); sin valor en el resto
    PluginId plugin;
    MidiSource midi;       ///< origen del binding (sólo `Binding`/`Panic` asignados)
    ControlAction control; ///< acción del binding (sólo `Binding`/`Panic` asignados)

    friend bool operator==(const MappingRow&, const MappingRow&) = default;
};

using ParamNamer = std::function<std::string(const ParamAddress&)>;

class MidiActivityTracker;

struct MappingBuildOptions
{
    ParamNamer paramName;     ///< nombre del parámetro (de `pluginDetail`); vacío = «parámetro N»
    std::string learningRow;  ///< id de la fila que aprende
    std::string capturingRow; ///< id de la fila de tecla que captura
    const MidiActivityTracker* activity = nullptr;
    bool mac = false; ///< nombres de teclas de macOS
};

/// Todas las filas, en este orden: pánico; por cada snapshot sus Program Change y su tecla; el resto de bindings en el
/// orden de la sesión; las direcciones OSC (sólo con OSC activo). Los huecos «Sin asignar» (PC y tecla de cada
/// snapshot, pánico) están siempre: el filtro los quita. Pura.
[[nodiscard]] std::vector<MappingRow> buildMappingRows(const RackState& state, const MappingBuildOptions& options = {});

struct MappingFilter
{
    std::string text; ///< subcadena sin distinguir mayúsculas ni tildes, sobre todas las columnas
    std::optional<MapSource> source;
    std::optional<ChannelId> channel; ///< sólo las filas con objetivo en ese canal (parámetro, bypass, mute)
    bool showUnassigned = true;

    [[nodiscard]] bool active() const noexcept
    {
        return !text.empty() || source || channel || !showUnassigned;
    }
    friend bool operator==(const MappingFilter&, const MappingFilter&) = default;
};

/// Las filas que pasan el filtro, en el mismo orden. Pura.
[[nodiscard]] std::vector<MappingRow> filterMappingRows(const std::vector<MappingRow>& rows,
                                                        const MappingFilter& filter);

/// «3 asignaciones», «1 asignación», «Sin asignaciones»; con filtro «2 de 12». Pura.
[[nodiscard]] std::string mappingCountText(const std::vector<MappingRow>& all, const std::vector<MappingRow>& shown);
/// Texto cuando no hay filas que enseñar (filtro sin resultados o tabla vacía). Pura.
[[nodiscard]] std::string mappingEmptyText(const MappingFilter& filter);

// ---- Reparto de las columnas ----------------------------------------------------------------------------------------

/// Reparto horizontal de una fila de la tabla. Con ancho suficiente (`wide`: 720 px de texto en Normal y 900 en Táctil)
/// las cinco columnas van en una línea; si no,
/// la fila tiene dos: fuente y detalle arriba; acción, objetivo y opciones debajo. Los botones y el último valor ocupan
/// siempre el mismo sitio, a la derecha.
struct MappingColumns
{
    struct Span
    {
        int x = 0;
        int w = 0;
        int line = 0; ///< 0 = primera línea de texto, 1 = segunda (sólo con `wide == false`)
        friend bool operator==(const Span&, const Span&) = default;
    };
    bool wide = true;
    Span source, detail, action, target, options, value;
    int learnX = 0, learnW = 0;
    int removeX = 0, removeW = 0;
    int rangeX = 0, rangeW = 0;
    int textLines = 1; ///< líneas de texto por fila
    friend bool operator==(const MappingColumns&, const MappingColumns&) = default;
};

/// Reparte `width` píxeles (ya sin el margen exterior) entre las columnas, el último valor y los botones. `control` es
/// el alto de control de la densidad (44 Normal, 56 Táctil) y `gap` la separación. Nada se solapa y los botones miden
/// al menos `control`. Pura.
[[nodiscard]] MappingColumns planMappingColumns(int width, int control, int gap);

// ---- Cabecera y último mensaje -------------------------------------------------------------------------------------

struct MappingHeader
{
    MidiIndicator indicator = MidiIndicator::Idle;
    std::string device;    ///< «Conectado: Pedalera USB», «Sin dispositivo MIDI…»
    std::string lastLine;  ///< «Último mensaje: CC 7 · canal 1 · valor 64»
    std::string learnLine; ///< «Esperando MIDI…»; vacío si no se aprende
    std::string error;
    friend bool operator==(const MappingHeader&, const MappingHeader&) = default;
};

/// `learningHere` = la fila que aprende es de esta vista (si no, se dice que hay un aprendizaje en curso). Pura.
[[nodiscard]] MappingHeader describeMappingHeader(const RackState& state, const std::vector<MidiDeviceInfo>& devices,
                                                  bool linked, bool learningHere);
/// «CC 7 · canal 1 · valor 64», «PC 5 · canal 1», «Nota 36 · canal 10 · velocidad 100». Pura.
[[nodiscard]] std::string describeMidiActivity(const MidiActivity& activity);

/// Últimos valores recibidos por origen. El motor sólo publica el último mensaje (cada 100 ms como mucho), así que la
/// vista lo va anotando para que cada fila enseñe el suyo. Pura.
class MidiActivityTracker
{
public:
    static constexpr std::size_t kMaxEntries = 64;

    /// Anota el mensaje si es distinto del último visto. true si era nuevo.
    bool observe(const std::optional<MidiActivity>& last);
    /// Último valor visto para ese origen (canal 0 = cualquiera); nullopt si no llegó nada.
    [[nodiscard]] std::optional<int> valueFor(const MidiSource& source) const;
    /// El valor ya formateado para la columna («64»); vacío si no hay.
    [[nodiscard]] std::string textFor(const MidiSource& source) const;
    void clear();

private:
    struct Entry
    {
        MidiSourceKind kind;
        int channel;
        int number;
        int value;
    };
    std::vector<Entry> entries_; ///< el más reciente al final
    std::optional<MidiActivity> last_;
};

/// Seguimiento del aprendizaje de una fila. Como `LearnTracker` (Ajustes), pero la identidad es el id de la fila. El
/// comando sale al instante y `learn.armed` tarda un delta: hasta verlo armado se espera como mucho `kArmGraceMs`;
/// cuando se ve armado y vuelve a `false` (llegó el mensaje, se canceló o caducó) la fila deja de aprender. Pura.
class MappingLearnTracker
{
public:
    static constexpr std::uint32_t kArmGraceMs = LearnTracker::kArmGraceMs;

    void start(std::string rowId, std::uint32_t nowMs);
    void cancel() noexcept;
    /// true si el objetivo cambió (la vista repinta la fila).
    bool update(bool armed, std::uint32_t nowMs);
    [[nodiscard]] const std::string& target() const noexcept
    {
        return target_;
    }
    [[nodiscard]] bool active() const noexcept
    {
        return !target_.empty();
    }

private:
    std::string target_;
    bool seenArmed_ = false;
    std::uint32_t startedMs_ = 0;
};

// ---- SHOW ----------------------------------------------------------------------------------------------------------

/// Aprender, añadir, editar y quitar asignaciones: no con SHOW (`MidiLearn`, `AddBinding`, `UpdateBinding`,
/// `RemoveBinding`, `SetSnapshotKeyTrigger`) y no sin enlace con el motor. La tabla se ve siempre. Pura.
[[nodiscard]] bool mappingEditable(bool showMode, bool linked) noexcept;
/// Motivo bajo el título cuando está en sólo lectura; vacío si es editable. Pura.
[[nodiscard]] std::string mappingLockText(bool showMode, bool linked);

// ---- Órdenes que genera cada edición --------------------------------------------------------------------------------

/// Una orden hacia `IRackSource`, como dato: la lógica decide, la vista la ejecuta con `applyMappingOp`.
struct MappingOp
{
    enum class Kind : std::uint8_t
    {
        LearnSnapshot, ///< `learnSnapshot(snapshot)`
        LearnPanic,    ///< `learnPanic()`
        LearnBinding,  ///< `learnBinding(action, label, replace)`
        ClearTrigger,  ///< `setSnapshotTrigger(snapshot, nullopt)`: quita sólo el `trigger.midi` del snapshot
        RemoveBinding, ///< `removeBinding(bindingId)`
        SetKey,        ///< `setSnapshotKeyTrigger(snapshot, text)`
        ClearKey,      ///< `setSnapshotKeyTrigger(snapshot, "")`
        AddBinding,    ///< `addBinding(source, action, label)`
        UpdateBinding  ///< `updateBinding(bindingId, source?, action?, label?)`
    };
    Kind kind = Kind::LearnPanic;
    SnapshotId snapshot;
    std::uint32_t bindingId = 0;
    ControlAction action;
    MidiSource source;
    std::string label;
    std::string text; ///< SetKey: la tecla en forma canónica
    std::optional<std::uint32_t> replace;
    std::optional<MidiSource> newSource;
    std::optional<ControlAction> newAction;
    std::optional<std::string> newLabel;

    friend bool operator==(const MappingOp&, const MappingOp&) = default;
};

/// «Aprender» sobre una fila. Vacío si la fila no se aprende (OSC) o es una tecla (se captura, no se aprende). Pura.
[[nodiscard]] std::vector<MappingOp> opsToLearn(const MappingRow& row);
/// «Quitar» sobre una fila asignada. Vacío si no hay nada que quitar o es de sólo lectura. Pura.
[[nodiscard]] std::vector<MappingOp> opsToRemove(const MappingRow& row);
/// Cambia el rango de un binding de parámetro. Vacío si la fila no es de parámetro o los valores no son válidos. Pura.
[[nodiscard]] std::vector<MappingOp> opsToSetRange(const MappingRow& row, float min, float max, bool inverted);
/// Asigna la tecla (forma canónica) al snapshot de la fila de tecla. Pura.
[[nodiscard]] std::vector<MappingOp> opsToSetKey(const MappingRow& row, const std::string& keyText);

/// Ejecuta una orden contra la fuente. El resultado es el de la fuente.
[[nodiscard]] CommandResult applyMappingOp(IRackSource& source, const MappingOp& op);

/// Etiqueta por defecto de un binding nuevo: «Parámetro · 2 · Voz › EQ › Gain». Pura.
[[nodiscard]] std::string defaultBindingLabel(const MappingRow& row);

// ---- Añadir asignación (flujo de la etapa d2)
// ------------------------------------------------------------------------

struct MapActionChoice
{
    MapAction action = MapAction::RecallSnapshot;
    std::string text; ///< «Parámetro de plugin»
    std::string hint; ///< frase corta bajo el rótulo
    bool enabled = true;
    std::string disabledReason; ///< «En la 1.1» para el fader
    friend bool operator==(const MapActionChoice&, const MapActionChoice&) = default;
};

/// Las acciones del paso 1, en orden. El fader viene deshabilitado «En la 1.1». Pura.
[[nodiscard]] std::vector<MapActionChoice> addActionChoices();

/// Lo que el usuario va eligiendo al añadir una asignación.
struct MappingDraft
{
    MapAction action = MapAction::Param;
    SnapshotId snapshot;
    ChannelId channel;
    PluginId plugin;
    std::optional<ParamId> param;
    float min = 0.0f;
    float max = 1.0f;
    bool inverted = false;
    MidiSourceKind kind = MidiSourceKind::ControlChange;
    int midiChannel = 0;       ///< 0 = cualquier canal
    std::optional<int> number; ///< CC, nota o programa; nullopt = aún sin introducir
    std::string label;

    friend bool operator==(const MappingDraft&, const MappingDraft&) = default;
};

/// Qué mensajes MIDI valen para esa acción: el parámetro admite CC y nota; bypass y mute, CC, nota y PC; el resto, los
/// tres. Pura.
[[nodiscard]] std::vector<MidiSourceKind> allowedSourceKinds(MapAction action);
/// La `ControlAction` del borrador, o nullopt si le falta el objetivo o no es válida (fader incluido). Pura.
[[nodiscard]] std::optional<ControlAction> draftAction(const MappingDraft& draft);
/// El origen escrito a mano, o nullopt si falta el número o no es válido. Pura.
[[nodiscard]] std::optional<MidiSource> draftSource(const MappingDraft& draft);
/// Qué falta para añadir a mano («Elige el plugin.», «Escribe el número de CC (0 a 127).»); vacío = listo. Pura.
[[nodiscard]] std::string draftProblem(const MappingDraft& draft, const RackState& state, bool manual);
/// La orden de «Añadir» a mano. Vacío si el borrador no está listo. Pura.
[[nodiscard]] std::vector<MappingOp> opsToAdd(const MappingDraft& draft, const RackState& state);
/// La orden de «Aprender» para un borrador (sin origen). Vacío si el objetivo no está completo. Pura.
[[nodiscard]] std::vector<MappingOp> opsToLearnDraft(const MappingDraft& draft, const RackState& state);

/// «2 · Voz» (índice 1-based y nombre del canal); «Canal borrado» si no existe. Pura.
[[nodiscard]] std::string channelTargetText(const RackState& state, ChannelId channel);
/// «2 · Voz › TDR Nova»; «Plugin borrado» si no existe. Pura.
[[nodiscard]] std::string pluginTargetText(const RackState& state, PluginId plugin);
/// «3 · Intro»; «Snapshot borrado» si no existe. Pura.
[[nodiscard]] std::string snapshotTargetText(const RackState& state, SnapshotId snapshot);
/// «0 % a 100 %» o «0 % a 100 %, invertido». Pura.
[[nodiscard]] std::string rangeText(float min, float max, bool inverted);
} // namespace backlinedsp::ui
