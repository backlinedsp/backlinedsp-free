#pragma once

// Grafo de audio del motor (WS-011). Dueño de las PluginInstance; compila en main la GraphDescription (orden, buffers,
// PDC), la publica con GraphExchange y la procesa en el hilo de audio como AudioRenderer. v1: monohilo, bloques del
// tamaño del driver, sin sub-bloques. Diseño detallado: ADR-0006.

#include "backlinedsp/Ids.h"
#include "backlinedsp/audio/AudioEngine.h"
#include "backlinedsp/audio/Meters.h"
#include "backlinedsp/graph/Rack.h"
#include "backlinedsp/params/ParamTypes.h"
#include "backlinedsp/plugins/PluginInstance.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace backlinedsp
{
/// Periodo recomendado para llamar a AudioGraph::runMaintenance(). Ajustar tras WS-003/WS-007.
inline constexpr int kGraphMaintenanceIntervalMs = 20;

/// Tiempo que la latencia de un plugin debe mantenerse en un valor nuevo antes de recompilar el PDC: algunos plugins la
/// cambian varias veces mientras se mueve un control (ADR-0006 §4). Ajustar tras WS-011/WS-020 (plugin de tortura).
inline constexpr int kLatencySettleMs = 100;

/// Tope de la latencia de un plugin y del retardo de compensación de una conexión (1,37 s a 48 kHz). Una latencia
/// reportada fuera de [0, tope] se recorta y se avisa con GraphWarningKind::LatencyClamped.
inline constexpr int kMaxCompensationSamples = 1 << 16;

/// Motivo por el que no se pudo compilar una descripción. @thread any @owner valor @blocking rt
enum class CommitError : std::uint8_t
{
    None,
    UnknownPlugin,    ///< un nodo Plugin apunta a una instancia no adoptada
    PluginReused,     ///< la misma instancia en dos nodos
    InvalidChannel,   ///< canal físico < 1 (uno que el dispositivo no tiene no es error: MissingPhysicalChannel)
    Cycle,            ///< la descripción no es acíclica (p. ej. un bus que se envía a sí mismo); `detail` da los nodos
    LayoutMismatch,   ///< ancho de un nodo distinto del que aceptó su plugin en prepare()
    InvalidNode,      ///< id repetido o con NodeSpace inválido, ancho fuera de 1..2, nodo sin los campos de su tipo
    InvalidConnection ///< extremo inexistente, puerto que el nodo no tiene, conexión repetida o anchos no adaptables
};

/// Aviso no fatal de una compilación: el grafo se publica igualmente. @thread any @owner valor @blocking rt
enum class GraphWarningKind : std::uint8_t
{
    OrphanNode,            ///< no llega a ninguna salida física: queda fuera del plan (no se procesa)
    SilentInput,           ///< Plugin sin conexiones en su puerto Main: procesa silencio (sirve a generadores)
    LatencyClamped,        ///< latencia reportada fuera de [0, kMaxCompensationSamples]; `value` = la reportada
    FixedLatencyExceeded,  ///< un grupo de salidas supera la latencia fija (Pro); `value` = su latencia real
    MissingPhysicalChannel ///< canal físico que el dispositivo abierto no tiene: se ignora; `value` = el canal
};

/// Un aviso de compilación. @thread any @owner valor @blocking rt
struct GraphWarning
{
    GraphWarningKind kind = GraphWarningKind::OrphanNode;
    NodeId node;
    int value = 0;
};

/// Cómo alinea el PDC las salidas físicas (ADR-0006 §4). @thread any @owner valor @blocking rt
enum class OutputAlignment : std::uint8_t
{
    PerGroup, ///< Free: se alinean las salidas que comparten algún canal físico (lo que se suma en un mismo canal)
    Global    ///< Pro: todas las salidas con la misma latencia (alineación entre racks)
};

/// Opciones de compilación. Los valores distintos de los de por defecto son funciones opcionales: sólo los fija el
/// composition root cuando un módulo de otra edición lo habilita. @thread main @owner valor @blocking no
struct GraphCompileOptions
{
    OutputAlignment outputAlignment = OutputAlignment::PerGroup;
    int fixedLatencySamples = 0; ///< > 0: cada grupo de salidas se rellena hasta este valor (latencia fija, Pro)

    friend constexpr bool operator==(const GraphCompileOptions&, const GraphCompileOptions&) noexcept = default;
};

/// Resultado de AudioGraph::commit(). @thread main @owner valor @blocking no
struct CommitResult
{
    CommitError error = CommitError::None;
    std::uint64_t generation = 0; ///< generación publicada si error == None
    std::string detail;
    std::vector<GraphWarning> warnings; ///< avisos de una compilación publicada

    /// ¿Se publicó? @thread any @owner valor @blocking rt
    [[nodiscard]] bool ok() const noexcept
    {
        return error == CommitError::None;
    }
};

/// Valores de parámetros de un plugin dentro de un recall, ya resueltos a ParamIndex en main.
/// @thread construido en main, leído en audio @owner RecallPlan @blocking rt (lectura)
struct RecallPluginParams
{
    PluginId plugin;
    std::vector<ParamEvent> events;
};

/// Estado destino de un recall de snapshot: se construye en main y se aplica entero al inicio de un único bloque
/// En el audio, los ids se buscan en tablas ordenadas del grafo vivo, sin asignar; lo que no exista
/// (plugin borrado, canal inactivo) se ignora.
/// @thread construido en main, leído en audio, destruido en main @owner AudioGraph desde submitRecall() @blocking rt
struct RecallPlan
{
    std::vector<RecallPluginParams> params; ///< ordenado por plugin
    std::vector<ChannelControl> channels;
    std::vector<PluginControl> plugins;
    // --- WS-056 ---
    /// Niveles de envío (nodos Send) del recall: se aplican en el mismo bloque que el resto (ADR-0006, WS-019). Un
    /// envío que no está en el grafo vivo se ignora, como un canal inactivo.
    std::vector<SendControl> sends;
    // --- fin WS-056 ---
};

/// Latencia de un canal tras compilar: la de su cadena y el retardo que añade el PDC para alinearlo. Se mide en la
/// entrada de su PhysicalOutput (incluye la alineación de salidas); sin salidas, en la salida de su trim.
/// @thread main @owner valor @blocking no
struct PathLatency
{
    ChannelId channel;
    int samples = 0;             ///< latencia total del canal (cadena + compensación)
    int compensationSamples = 0; ///< parte añadida por el PDC (samples menos su ruta más larga sin compensar)
};

/// Llegada de la señal a un nodo, en muestras desde la entrada física (ADR-0006 §4).
/// @thread main @owner valor @blocking no
struct NodeLatency
{
    NodeId node;
    int inputSamples = 0;  ///< en sus puertos, ya alineados
    int outputSamples = 0; ///< inputSamples + latencia del plugin (0 en los demás tipos)
};

/// Retardo que el PDC inserta en una conexión, incluida la alineación de salidas. @thread main @owner valor @blocking
/// no
struct ConnectionDelay
{
    Connection connection;
    int delaySamples = 0;
};

/// Informe de latencia del grafo vivo para la vista Cadena: latencia por ruta y dónde inserta retardos el PDC.
/// @thread main @owner valor @blocking no
struct LatencyReport
{
    std::uint64_t generation = 0;
    std::vector<PathLatency> channels;
    std::vector<NodeLatency> nodes;      ///< en orden de proceso; sin los nodos huérfanos
    std::vector<ConnectionDelay> delays; ///< sólo las conexiones con retardo > 0
    int maxOutputSamples = 0;
};

// --- WS-219 (ADR-0018) ---
/// Qué suena al escuchar la entrada de un canal (AudioGraph::inputListenKind), según el grafo publicado.
/// @thread any @owner valor @blocking rt
enum class InputListenKind : std::uint8_t
{
    Unchanged, ///< sin cruce (sin plugins ni ramas, o canal fuera del grafo): suena igual que sin escucha
    Dry,       ///< su pre cruza hacia el seco de su entrada: suena la entrada con su ganancia, sin la cadena
    Silent     ///< su pre cruza hacia el silencio: la entrada no llega al pre por puertos Main (sólo key, generador)
};
// --- fin WS-219 ---

/// Bloques en los que la salida de un plugin traía NaN o Inf. @thread main @owner valor @blocking no
struct PluginNonFinite
{
    PluginId plugin;
    std::uint64_t blocks = 0; ///< trozos de render con alguna muestra NaN o Inf en su salida (sustituidas por 0)
};

/// Diagnóstico del render (WS-011 c): lo que el grafo corrige en el hilo de audio sin cortar el audio. Los contadores
/// sólo crecen mientras vive el grafo; el motor calcula los incrementos entre dos lecturas (ADR-0006 anexo I punto 5).
/// @thread main @owner valor @blocking no
struct RenderDiagnostics
{
    std::uint64_t nonFiniteOutputs = 0;   ///< salidas de nodo Plugin saneadas: una por nodo y trozo de render
    std::uint64_t oversizeBlocks = 0;     ///< bloques del driver mayores que RenderSpec::maxBlockSize (en trozos)
    std::vector<PluginNonFinite> plugins; ///< plugins adoptados con algún bloque saneado, ordenados por id
};

/// Grafo de audio. Como AudioRenderer: prepareToRender() prepara todas las instancias adoptadas, relee sus latencias y
/// recompila; render() hace GraphExchange::acquire(), adopta el RecallPlan pendiente, procesa los nodos en orden con
/// los fundidos de transición y actualiza medidores; releaseRender() libera las instancias (ADR-0006, anexo A). Los
/// controles de host viven en bloques atómicos estables que los grafos compilados referencian, así que cambiarlos no
/// recompila y un grafo nuevo los hereda sin copiarlos.
/// @thread main salvo render() (audio) @owner composition root del motor @blocking ver métodos
class AudioGraph : public AudioRenderer
{
public:
    /// Recibe una instancia ya preparada; el grafo pasa a ser su dueño. No suena hasta un commit() que la use.
    /// false si el id ya existe. @thread main @owner toma la propiedad de `instance` @blocking no
    virtual bool adoptPlugin(PluginId id, std::unique_ptr<PluginInstance> instance) = 0;

    /// Como adoptPlugin(id, instance), con el ProcessSetup con el que se preparó: commit() compara su ancho con el del
    /// nodo (LayoutMismatch) y prepareToRender() la re-prepara con el mismo ancho y sidechain. Sin él se toma el ancho
    /// del bus principal que declara el plugin (description().numInputs, 1 o 2) y su sidechain declarado.
    /// @thread main @owner toma la propiedad de `instance` @blocking no
    virtual bool adoptPlugin(PluginId id, std::unique_ptr<PluginInstance> instance, const ProcessSetup& prepared) = 0;

    /// Saca una instancia que ya no está en la descripción vigente. Se destruye en main cuando el último grafo
    /// compilado que la usaba se haya retirado (runMaintenance()). false si sigue en uso o no existe. Antes hay que
    /// cerrar su editor. @thread main @owner el grafo destruirá la instancia más tarde, en main @blocking no
    virtual bool retirePlugin(PluginId id) = 0;

    /// Instancia adoptada; nullptr si no existe.
    /// @thread main @owner puntero prestado, válido hasta retirePlugin() de ese id @blocking no
    virtual PluginInstance* findPlugin(PluginId id) = 0;

    /// Valida, compila (orden topológico, buffers, PDC, medidores) y publica `description`. Se aplica al inicio del
    /// siguiente bloque. @thread main @owner sin transferencia @blocking no (asigna; nunca espera al audio)
    virtual CommitResult commit(const GraphDescription& description) = 0;

    /// Última descripción publicada. @thread main @owner referencia prestada, válida hasta el próximo commit()
    /// @blocking no
    virtual const GraphDescription& description() const = 0;

    /// Ganancia y mute de un canal (rampa corta en el audio). @thread main @owner sin transferencia @blocking no
    virtual void setChannelControl(const ChannelControl& control) = 0;

    /// Bypass de host de un plugin. @thread main @owner sin transferencia @blocking no
    virtual void setPluginControl(const PluginControl& control) = 0;

    /// Ganancia y mute de un envío (rampa corta en el audio). @thread main @owner sin transferencia @blocking no
    virtual void setSendControl(const SendControl& control) = 0;

    /// WS-211 (ADR-0017): ganancia de entrada de un canal (rampa corta en el audio, sin recompilar). Un canal que aún
    /// no está en el grafo la recibe al entrar; uno que sale la olvida al retirarse su bloque. Un NaN se rechaza (la
    /// ganancia no cambia); fuera de −24..+12 dB (±inf incluido) se satura al extremo. WS-215: ya no hay ganancia de
    /// salida de la cadena.
    /// @thread main @owner sin transferencia @blocking no
    virtual void setChannelStageControl(const ChannelStageControl& control) = 0;

    /// Cambia las opciones de compilación y recompila la descripción vigente.
    /// @thread main @owner sin transferencia @blocking no (asigna; nunca espera al audio)
    virtual CommitResult setCompileOptions(const GraphCompileOptions& options) = 0;

    /// Opciones de compilación vigentes. @thread main @owner valor @blocking no
    virtual GraphCompileOptions compileOptions() const = 0;

    /// Valores actuales de los controles (copia de la vista de main). @thread main @owner devuelve una copia
    /// @blocking no
    virtual HostControls controls() const = 0;

    /// Entrega un recall para el próximo bloque. Si ya había uno pendiente sin aplicar, lo sustituye. Con el callback
    /// parado se aplica en el acto. @thread main @owner toma la propiedad de `plan` @blocking no
    virtual void submitRecall(std::unique_ptr<RecallPlan> plan) = 0;

    /// Tareas periódicas en main (cada kGraphMaintenanceIntervalMs): destruye grafos, planes, líneas de retardo e
    /// instancias cuyo último grafo ya se retiró; recompila si latencySamples() de alguna instancia lleva
    /// kLatencySettleMs en un valor distinto del compilado (ADR-0006 §4).
    /// @thread main @owner destruye lo retirado @blocking sí (destruir un plugin puede tardar)
    virtual void runMaintenance() = 0;

    /// Latencia por canal del grafo vivo ("Latencia: 4.2 ms"). @thread main @owner devuelve una copia
    /// @blocking no
    virtual std::vector<PathLatency> latencies() const = 0;

    /// Latencia por nodo y retardos insertados del grafo vivo (vista Cadena). @thread main @owner devuelve una copia
    /// @blocking no
    virtual LatencyReport latencyReport() const = 0;

    /// Medidores ChannelPost y PluginOutput y, WS-211, kMeterPointChannelInput, en ese orden; éste, «sin dato» con la
    /// medición de etapas apagada (setStageMeters). El audio sólo mide el de las entradas que son una suma (buses y
    /// canales sin entradas); el de una entrada física sale con 0 y lo compone el motor (WS-215: el grafo publica el
    /// punto para que el motor sepa qué canales procesa y si la medición tiene dato). @thread main
    /// @owner referencia prestada, misma vida que el grafo @blocking no
    virtual MeterSource& meters() = 0;

    /// Contadores de diagnóstico del render: salidas de plugin con NaN o Inf saneadas y bloques del driver fuera de
    /// contrato. Añadido en WS-011 c. @thread main @owner devuelve una copia @blocking no
    virtual RenderDiagnostics renderDiagnostics() const = 0;

    // --- WS-050 ---
    /// Botón de pánico: con `on`, todos los plugins del grafo pasan al seco retrasado (bypass efectivo con su latencia
    /// compilada: el PDC no cambia) y los envíos a bus se silencian, con una rampa de 5 ms; trims, mute y routing
    /// siguen. Es un control: no recompila, no toca los controles propios (setPluginControl, setSendControl y los
    /// recalls se siguen aplicando "por debajo") y sobrevive a commit() y a prepareToRender(). Con `false` cada plugin
    /// y cada envío vuelve a su valor propio. @thread main @owner sin transferencia @blocking no
    virtual void setPanic(bool on) = 0;

    /// ¿Está el pánico activo? @thread main @owner valor @blocking no
    [[nodiscard]] virtual bool panic() const = 0;
    // --- fin WS-050 ---

    // --- WS-211 (ADR-0017) ---
    /// Medición bajo demanda de las etapas (kMeterPointChannelInput): con `false` (por
    /// defecto) el audio no las mide y sus lecturas salen «sin dato» (kMeterNoData); con `true` el audio las mide desde
    /// el bloque siguiente, empezando de cero (sin restos de un encendido anterior), y salen «sin dato» hasta que ese
    /// bloque termina. Sólo la medición: las ganancias de etapa suenan igual con o sin ella. El motor lo enciende
    /// cuando algún cliente pide esos puntos (parte b). Un atómico que el audio lee una vez por bloque; sobrevive a
    /// commit() y a prepareToRender(). @thread main @owner sin transferencia @blocking no
    virtual void setStageMeters(bool on) = 0;

    /// ¿Está encendida la medición de las etapas? @thread main @owner valor @blocking no
    [[nodiscard]] virtual bool stageMeters() const = 0;
    // --- fin WS-211 ---

    // --- WS-219 (ADR-0018) ---
    /// «Escuchar entrada» de un canal: con `on`, el pre del canal cruza en kPanicRampMs (5 ms) hacia el seco de su
    /// entrada (con su ganancia de entrada, retrasado el PDC del canal hasta el pre: sale alineado), el mismo cruce que
    /// el pánico, sólo en este canal; con `false` vuelve a su cadena. Lo que sale del pre (salida, salida a grupo,
    /// envíos pre y post, keys de toma clásica, medidor `ChannelPost`) lleva el seco; fader, mute y solo siguen; los
    /// plugins siguen procesando. Los envíos a bus no se callan (eso es sólo del pánico). Es un control: no recompila,
    /// no asigna en el audio y sobrevive a commit() y a prepareToRender(). Un canal que aún no tiene cruce (o que aún
    /// no está en el grafo) lo recibe cuando lo gane (el bloque nace en seco); un commit sin el canal en la descripción
    /// lo olvida. Con el callback parado se aplica en el acto, sin rampa. Canal inválido: no hace nada. @thread main
    /// @owner sin transferencia @blocking no
    virtual void setInputListen(ChannelId channel, bool on) = 0;

    /// Quita la escucha de todos los canales (con rampa si el callback está en marcha). @thread main
    /// @owner sin transferencia @blocking no
    virtual void clearInputListen() = 0;

    /// Qué suena al escuchar la entrada de `channel` en el último grafo publicado: Unchanged (sin cruce o fuera del
    /// grafo), Dry o Silent (la entrada no llega a su pre por el principal). @thread main @owner valor @blocking no
    [[nodiscard]] virtual InputListenKind inputListenKind(ChannelId channel) const = 0;
    // --- fin WS-219 ---
};

/// Crea el grafo (WS-011). @thread main @owner el llamante recibe la propiedad @blocking no
std::unique_ptr<AudioGraph> createAudioGraph();
} // namespace backlinedsp
