#pragma once

// WS-153 (fase c): modelo de los «cortes de audio» (xruns) tal como los publica el motor y lógica pura para explicarlos
// (sin JUCE; todo se prueba sin ventanas). El motor ya clasifica, deduplica y guarda el historial
// (`engine.audio.xruns`, `audio.xrunLog`, docs/protocol.md); aquí sólo se convierte en frases de técnico de sonido:
// rótulo de la barra, estado del contador, desglose por causa, último corte, consejo según causa y dispositivo, y filas
// del historial. Los textos son los de la especificación de WS-159 (§1, §2, §4). @thread main

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Clase de un corte (`kind` del protocolo). Sólo `Overload`, `Late` y `Driver` suman al total.
enum class CutKind : std::uint8_t
{
    Overload,    ///< el callback se pasó de su periodo
    Late,        ///< el sistema llamó tarde
    Driver,      ///< lo avisó el driver
    Startup,     ///< dentro de los 2 s de gracia tras abrir el audio: no cuenta
    Interruption ///< hueco de más de 1 s (suspensión...): no cuenta
};

enum class CutEntryType : std::uint8_t
{
    Cut,
    Reset,
    DeviceOpened,
    DeviceLost,
    DeviceRestored
};

enum class SinceReason : std::uint8_t
{
    Open,
    User,
    DeviceRestored
};

/// WS-159: uno de los procesos más activos cuando se registró un corte (`topProcesses` de `audio.xrunLog`).
struct CutProcess
{
    std::string name;
    double cpuPercent = 0.0;
    friend bool operator==(const CutProcess&, const CutProcess&) = default;
};

/// Una entrada del historial (`audio.xrunLog`) o `engine.audio.xruns.last`.
struct CutEntry
{
    std::uint64_t seq = 0;
    CutEntryType type = CutEntryType::Cut;
    CutKind kind = CutKind::Overload; ///< sólo en `Cut`
    std::string source;               ///< callback | gap | driver
    double valueMs = 0.0;             ///< duración (0 en `driver`)
    double periodMs = 0.0;
    double msSinceStreamStart = -1.0; ///< < 0 = no se sabe
    int driverXruns = 0;
    std::int64_t atMs = 0;       ///< reloj del motor
    std::int64_t wallTimeMs = 0; ///< ms desde 1970 UTC
    std::string wallTime;        ///< hora local legible («2026-11-12T21:07:44.123+01:00»)
    std::string backend, device, reason;
    /// WS-334 (4c): `reason` con forma (JSON de `{"code","args"}`, `reasonCause` de `deviceLost`); vacío = sin forma.
    /// Sólo compone el texto de la fila; `reason` sigue siendo el texto del motor.
    std::string reasonCause;
    double sampleRate = 0.0;
    int bufferSize = 0;
    std::vector<CutProcess> topProcesses; ///< WS-159: los 3 más activos al registrar el corte (vacío = sin muestreador)
    friend bool operator==(const CutEntry&, const CutEntry&) = default;
};

/// Desde cuándo cuenta el contador (`engine.audio.xruns.since`).
struct CutsSince
{
    std::int64_t atMs = 0;
    std::int64_t wallTimeMs = 0;
    std::string wallTime;
    SinceReason reason = SinceReason::Open;
    friend bool operator==(const CutsSince&, const CutsSince&) = default;
};

/// Lo que el estado del motor dice de los cortes (`engine.audio.xruns`). `known` = el motor lo publica; con un motor
/// anterior a WS-153 sólo vale `total` (la regla de respaldo) y la interfaz enseña la cifra y un aviso.
struct CutsSummary
{
    bool known = false;
    std::uint64_t total = 0;
    std::uint64_t overload = 0, late = 0, driver = 0;
    std::uint64_t startup = 0, interruptions = 0; ///< no cuentan en `total`
    std::optional<CutsSince> since;
    std::optional<CutEntry> last;
    std::uint64_t lastSeq = 0;
    friend bool operator==(const CutsSummary&, const CutsSummary&) = default;
};

/// Respuesta a `audio.xrunLog` ya interpretada.
struct CutsLogReply
{
    std::vector<CutEntry> entries;
    std::uint64_t lastSeq = 0;
    std::uint64_t dropped = 0;       ///< entradas posteriores a `sinceSeq` que ya no se guardan
    std::uint64_t droppedEvents = 0; ///< cortes reales que nunca llegaron al historial (nunca baja)
    std::optional<CutsSince> since;
    int capacity = 200;
};

/// Historial acumulado en la interfaz (se pide de forma incremental con `sinceSeq`). No va en RackState: las vistas lo
/// leen cuando `seq` cambia.
struct CutsLog
{
    std::uint64_t seq = 0; ///< sube con cada respuesta (buena o mala)
    bool loaded = false;   ///< ya llegó alguna respuesta buena
    bool ok = true;        ///< la última respuesta fue buena
    std::string error;
    std::vector<CutEntry> entries; ///< ascendente por `seq`, sin repetidos, como mucho `capacity`
    std::uint64_t lastSeq = 0;     ///< mayor `seq` visto
    std::uint64_t dropped = 0;
    std::uint64_t droppedEvents = 0;
    int capacity = 200;
};

namespace cuts
{
/// El contador de la barra pasa a gris con 0, a aviso sin relleno con cortes antiguos y a relleno si el último fue hace
/// menos de `kRecentMs`.
inline constexpr std::int64_t kRecentMs = 60'000;
inline constexpr std::uint64_t kBarCap = 999'999;
/// Con menos de 3 cortes el consejo es «observa».
inline constexpr std::uint64_t kMinCutsForAdvice = 3;

enum class CounterLook : std::uint8_t
{
    Zero,  ///< `0 cortes`, gris, con comprobación
    Old,   ///< aviso, sin relleno
    Recent ///< relleno
};

enum class Cause : std::uint8_t
{
    Overload,
    Late,
    Driver
};

enum class BackendKind : std::uint8_t
{
    Unknown,
    WindowsShared,    ///< «Windows Audio» (WASAPI compartido)
    WindowsExclusive, ///< exclusivo o baja latencia
    Asio,
    DirectSound,
    CoreAudio
};

enum class HistoryFilter : std::uint8_t
{
    SinceReset, ///< por defecto: desde la última marca que puso los contadores a cero
    CutsOnly,
    All
};

// ---- Barra
/// «0 cortes», «1 corte», «3 cortes» (tope visual 999999).
[[nodiscard]] std::string counterText(std::uint64_t total);
[[nodiscard]] CounterLook counterLook(const CutsSummary& s, std::int64_t nowWallMs) noexcept;
/// El corte sumó al total (no es de arranque ni una interrupción).
[[nodiscard]] bool countsInTotal(CutKind kind) noexcept;
/// Nombre accesible del contador («3 cortes de audio. Abrir el panel de cortes»); sin el tiempo del último corte, para
/// que no cambie cada segundo.
[[nodiscard]] std::string counterAccessibleName(const CutsSummary& s, bool panelOpen);

// ---- Tiempo
/// «hace 12 s» (< 60), «hace 4 min», «hace 2 h»; un reloj adelantado (negativo) da «hace 0 s».
[[nodiscard]] std::string agoText(std::int64_t deltaMs);
/// «45 s», «3 min 40 s», «2 h 5 min».
[[nodiscard]] std::string durationText(double ms);
/// «21:07» o «21:07:42» sacado de la hora local legible del motor; vacío si no se lee.
[[nodiscard]] std::string clockOf(const std::string& wallTime, bool seconds = false);

// ---- Resumen
[[nodiscard]] std::string sinceText(const CutsSince& since);
/// «Sin cortes de audio desde las 21:04. Todo bien.»
[[nodiscard]] std::string emptyText(const std::optional<CutsSince>& since);
/// «Poner a cero» está disponible salvo que ya esté a cero tras ponerlo a cero el usuario (nada que reiniciar).
[[nodiscard]] bool resetEnabled(const CutsSummary& s) noexcept;
/// «Contador a cero · 21:30».
[[nodiscard]] std::string resetDoneText(const std::string& hhmm);

// ---- Causas
[[nodiscard]] bool isMacBackend(const std::string& backend);
/// La causa más frecuente (empate: gana `Overload`, luego `Late`); nullopt con total 0.
[[nodiscard]] std::optional<Cause> dominantCause(const CutsSummary& s) noexcept;
/// Las causas por número descendente (empate: Overload, Late, Driver).
[[nodiscard]] std::vector<Cause> rankedCauses(const CutsSummary& s);
[[nodiscard]] std::uint64_t causeCount(const CutsSummary& s, Cause c) noexcept;
[[nodiscard]] std::string causeName(Cause c, bool mac);
[[nodiscard]] std::string causeSentence(Cause c, bool mac);
/// Nombre corto de una clase de corte para «Último» y el historial.
[[nodiscard]] std::string kindName(CutKind k, bool mac);

// ---- Último corte
/// «Último: hace 12 s · Windows llamó tarde · 23 ms»; sin ms en `driver`; «(no cuenta)» en arranque e interrupción.
[[nodiscard]] std::string lastText(const CutEntry& e, std::int64_t nowWallMs, bool mac);
/// «Con un búfer de 5,3 ms; llevaba 3 min 40 s con el audio en marcha.»; vacío si no hay datos.
/// `sampleRate` (el del motor) permite decir el búfer en muestras y en ms del mismo origen (el `periodMs` del corte);
/// sin tasa sólo en ms.
[[nodiscard]] std::string lastDetailText(const CutEntry& e, double sampleRate = 0.0);

// ---- Consejo
[[nodiscard]] BackendKind backendKindOf(const std::string& backendName);
[[nodiscard]] std::string backendKindName(BackendKind k);

struct AdviceContext
{
    bool showMode = false;
    int bufferSize = 0;           ///< búfer vigente en muestras (0 = no se sabe)
    std::vector<int> bufferSizes; ///< los que ofrece el dispositivo
    double sampleRate = 0.0;
};

struct AdviceItem
{
    Cause cause = Cause::Overload;
    std::string main;              ///< la recomendación principal
    std::vector<std::string> then; ///< «Después:» (1 o 2 pasos)
};

struct Advice
{
    enum class Mode : std::uint8_t
    {
        Nothing, ///< sin cortes: «No hace falta tocar nada.»
        Observe, ///< menos de 3 cortes: «observa»
        Causes   ///< consejo por causa (una o dos)
    };
    Mode mode = Mode::Nothing;
    std::string text;              ///< `Nothing` y `Observe`
    std::vector<AdviceItem> items; ///< `Causes`: la dominante y, si pesa menos del 60 %, la siguiente
    bool pointsToDevice = false;   ///< algún paso se hace en Canales › Dispositivo
};

[[nodiscard]] Advice adviceFor(const CutsSummary& s, BackendKind backend, const AdviceContext& ctx);
/// «Sube el búfer un escalón en Canales › Dispositivo (de 128 a 256 muestras; de 2,7 ms a 5,3 ms de latencia).»
[[nodiscard]] std::string bufferStepText(const AdviceContext& ctx);

// ---- Historial
struct HistoryRow
{
    enum class Style : std::uint8_t
    {
        Cut,     ///< corte que cuenta
        NoCount, ///< arranque o interrupción: «(no cuenta)»
        Mark     ///< reinicio o cambio de dispositivo
    };
    std::uint64_t seq = 0;
    Style style = Style::Cut;
    std::string time; ///< «21:07:42»
    std::string text; ///< «Windows llamó tarde · 23 ms»
    std::string detail;
    /// WS-190 (b): lo que añaden las extensiones (`UiExtension::cutDetail`); lo pone el panel. Con la Pro, «Entonces
    /// trabajaban más: …» (WS-261); en la Free, vacío.
    std::string extension;
};

/// Filas del historial, la más reciente primero.
[[nodiscard]] std::vector<HistoryRow> historyRows(const std::vector<CutEntry>& entries, HistoryFilter filter, bool mac,
                                                  double sampleRate = 0.0);
/// Suma al historial las entradas nuevas de una respuesta (sin repetir `seq`, ascendente, tope `capacity`).
void mergeLog(CutsLog& log, const CutsLogReply& reply);
/// Marca la respuesta como fallida sin perder lo ya cargado.
void failLog(CutsLog& log, const std::string& error);
/// El `sinceSeq` con el que pedir sólo lo nuevo.
[[nodiscard]] std::uint64_t nextSinceSeq(const CutsLog& log) noexcept;
/// ¿Hay que pedir el historial? (el panel está abierto y `lastSeq` del estado pasa del que ya se tiene o nunca se
/// pidió)
[[nodiscard]] bool logStale(const CutsSummary& s, const CutsLog& log) noexcept;

// ---- Texto para copiar
[[nodiscard]] std::string summaryText(const CutsSummary& s, const std::string& backend, std::int64_t nowWallMs);
} // namespace cuts
} // namespace backlinedsp::ui
