#pragma once

// PluginInstance y ParameterModel sobre un plugin CLAP (WS-014 a), con una capa propia sobre los headers MIT de clap
// y su GUI (WS-014 b, extensión clap.gui, ver ClapEditorSurface.h). Sin cabeceras de clap ni de JUCE aquí
// (declaración adelantada). No es API pública.
//
// Hilos (ADR-0005): process() es el único método de audio y no asigna, no bloquea, no hace E/S ni loguea de forma
// síncrona. El host CLAP de cada instancia expone thread-check, log, params, latency, state, audio-ports, tail y gui;
// lo que el plugin pide desde cualquier hilo (request_restart, request_callback, request_flush, rescan,
// latency.changed, tail.changed, log y las peticiones de gui salvo request_resize en main) sólo toca atómicos o colas
// preasignadas, y main lo atiende en dispatchPendingEvents(), que también llama un temporizador de JUCE cada
// kPluginEventPollIntervalMs mientras viva la instancia (si hay MessageManager). La GUI sólo se toca en main y nunca
// toma la puerta del audio.
//
// thread-check por papel: is_audio_thread() es true dentro de process() y de las llamadas que el host hace en papel de
// audio (start/stop_processing, flush con el plugin activo); is_main_thread() es true en el hilo que creó la instancia
// fuera de ese papel. Cualquier otro hilo no es ni main ni audio.
//
// Reinicio (CLAP 1.2: la latencia y los puertos sólo cambian en activate): request_restart -> main pide aparcar; el
// audio llama a stop_processing en su siguiente bloque, devuelve el plugin a main y da silencio en las lanes Main hasta
// que main termina deactivate -> activate. Si el audio no llama a process() durante kClapAudioIdleMs, main toma el
// plugin directamente. Lo mismo vale para el flush de parámetros fuera de proceso (request_flush).
//
// Sidechain (ADR-0006 §3): las lanes Sidechain del AudioBlock van al primer puerto de entrada que no es el principal;
// los demás puertos de entrada reciben silencio y los de salida extra van a un scratch que se descarta.

#include "backlinedsp/plugins/PluginInstance.h"
#include "plugins/HostedPluginInstance.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct clap_plugin;
struct clap_host;
struct clap_plugin_gui;

namespace backlinedsp::plugins_detail
{
class ClapLibrary;
class ClapPluginInstance;

/// `PluginState::codec` de CLAP (ADR-0004 §5).
inline constexpr std::string_view kClapStateCodec = "clap.state";

/// Tiempo sin llamadas a process() a partir del cual main considera parado el audio de la instancia y toma el plugin
/// para reiniciarlo o hacer flush fuera de proceso. Ajustar tras WS-011 (b).
inline constexpr int kClapAudioIdleMs = 100;

/// Mensajes de log que el audio puede encolar entre dos ticks de main; si se llena, se descartan y se cuentan.
inline constexpr std::size_t kClapLogQueueCapacity = 64;

/// Bytes de texto por mensaje de log encolado desde el audio (se recorta el resto).
inline constexpr std::size_t kClapLogMessageBytes = 240;

/// Puerto de audio que declara el plugin. @thread main @owner valor @blocking no
struct ClapPortInfo
{
    std::uint32_t id = 0;
    std::uint32_t channels = 0;
    bool isMain = false;
    std::uint32_t inPlacePair = 0xFFFF'FFFFu; ///< CLAP_INVALID_ID si no admite in-place
    std::string name;
};

/// Puertos leídos con el plugin desactivado. @thread main @owner valor @blocking no
struct ClapPortLayout
{
    std::vector<ClapPortInfo> inputs;
    std::vector<ClapPortInfo> outputs;
    int mainInput = -1;      ///< índice en `inputs` del puerto principal; -1 si no hay
    int mainOutput = -1;     ///< índice en `outputs` del puerto principal; -1 si no hay
    int sidechainInput = -1; ///< primer puerto de entrada que no es el principal; -1 si no hay
};

/// Lado del host de la GUI de una instancia: la superficie de editor CLAP (ClapEditorSurface.cpp) mientras la GUI
/// existe. La instancia lo llama siempre en main: request_resize en main, en el acto (debe contestar); el resto de
/// peticiones del plugin, en dispatchPendingEvents(), fuera de la llamada del plugin.
/// @thread main @owner la superficie; se registra con setGuiClient() @blocking ver métodos
class ClapGuiClient
{
public:
    virtual ~ClapGuiClient() = default;

    /// request_resize en main (píxeles de la API: físicos en win32). true = aceptado y ya aplicado por el host.
    virtual bool onGuiRequestResize(std::uint32_t width, std::uint32_t height) = 0;

    /// request_resize que llegó desde otro hilo (ya contestado con true): aplicarlo o deshacerlo con set_size.
    virtual void onGuiDeferredResize(std::uint32_t width, std::uint32_t height) = 0;

    virtual void onGuiRequestShow() = 0;
    virtual void onGuiRequestHide() = 0;

    /// `closed`: la ventana flotante se cerró o se perdió la GUI; con `wasDestroyed` el host debe llamar a destroy.
    virtual void onGuiClosed(bool wasDestroyed) = 0;

    virtual void onGuiResizeHintsChanged() = 0;

    /// La instancia se destruye con la GUI aún creada (contrato roto: PluginEditorHost::close() antes de retirar el
    /// plugin). El cliente llama a gui.destroy en el acto y deja de tocar la instancia.
    virtual void onGuiInstanceDestroyed() = 0;
};

/// Instancia de plugin CLAP. Se crea con createClapInstance() y se destruye en main.
/// @thread ver métodos @owner como PluginInstance @blocking ver métodos
class ClapPluginInstance final : public HostedPluginInstance
{
public:
    ~ClapPluginInstance() override;

    ClapPluginInstance(const ClapPluginInstance&) = delete;
    ClapPluginInstance& operator=(const ClapPluginInstance&) = delete;

    // --- PluginInstance --------------------------------------------------------------------------------------------
    const PluginDescription& description() const noexcept override;
    ParameterModel& parameters() noexcept override;
    bool prepare(const ProcessSetup& setup) override;
    void release() override;
    void process(AudioBlock& io, std::span<const ParamEvent> recallEvents) noexcept override;
    int latencySamples() const noexcept override;
    std::optional<PluginState> getState() override;
    bool setState(const PluginState& state) override;
    bool hasEditor() const override;

    // --- HostedPluginInstance (WS-014 b) -------------------------------------------------------------------------
    /// Cola del plugin en segundos (`tail.get` / frecuencia de muestreo); infinito si el plugin da INT32_MAX o más.
    /// 0 antes de prepare(). @thread any @owner valor @blocking rt
    double tailSeconds() const noexcept override;

    /// Registra el listener común (nullptr = ninguno). @thread main @owner no toma la propiedad @blocking no
    void setEventListener(PluginEventListener* listener) override;

    /// Atiende en el acto lo que el plugin pidió (callback, flush, rescan, reinicio, cola, log, gui) y entrega los
    /// avisos. @thread main @owner sin transferencia @blocking sí (llama al plugin)
    void dispatchPendingEvents() override;

    /// ¿prepare() correcto y sin release() posterior (ni reinicio fallido)? @thread any @owner valor @blocking rt
    bool isPrepared() const noexcept override;

    /// Formato con el que se preparó (válido si isPrepared()). @thread main @owner valor @blocking no
    ProcessSetup currentSetup() const override;

    /// Duración de la última llamada a getState()/setState(), en microsegundos. @thread main @owner valor @blocking no
    std::int64_t lastStateCallMicros() const noexcept override;

    /// Ventana del motor con la GUI del plugin (clap.gui) incrustada bajo la barra, o flotante si el plugin sólo
    /// admite ventana propia (ver ClapEditorSurface.h).
    std::unique_ptr<EditorSurface> createEditorSurface(const EditorSurfaceOptions& options, EditorSurfaceClient& client,
                                                       std::string& error) override;

    /// WS-115: mide la GUI sin ventana (measureClapEditor).
    std::optional<EditorSize> measureEditor(EditorMeasureStats& stats) override;

    // --- Propias de CLAP --------------------------------------------------------------------------------------------
    /// Puertos de audio leídos la última vez que el plugin estuvo desactivado. @thread main @owner referencia prestada
    /// @blocking no
    const ClapPortLayout& ports() const noexcept;

    /// ¿Declara puertos de notas de entrada (MIDI)? Sin uso en v1 (efectos). @thread main @owner valor @blocking no
    bool acceptsNotes() const noexcept;

    /// Mensajes de log recibidos sin listener (los últimos 256). @thread main @owner devuelve una copia @blocking no
    std::vector<PluginLogMessage> takeLogMessages();

    /// Mensajes del audio descartados por cola llena. @thread any @owner valor @blocking rt
    std::uint64_t droppedLogMessages() const noexcept;

    /// Eventos de recall que llegaron mientras main tenía el plugin (reinicio en curso) y no se aplicaron.
    /// @thread any @owner valor @blocking rt
    std::uint64_t droppedRecallEvents() const noexcept;

    /// Bloques en los que el plugin devolvió CLAP_PROCESS_ERROR (salida descartada: silencio en las lanes Main).
    /// @thread any @owner valor @blocking rt
    std::uint64_t processErrorCount() const noexcept;

    /// ¿Devolvió false start_processing? Hasta el próximo prepare() la instancia da silencio. @thread main (o el audio
    /// que procesa) @owner valor @blocking rt
    bool startProcessingFailed() const noexcept;

    /// Reinicios (deactivate + activate) atendidos tras request_restart o rescan. @thread main @owner valor
    /// @blocking no
    int restartCount() const noexcept;

    /// Veces que el plugin llamó a `state.mark_dirty`. @thread any @owner valor @blocking rt
    std::uint32_t dirtyMarks() const noexcept;

    /// Plugin y host CLAP subyacentes (tests). @thread any @owner puntero prestado, misma vida @blocking rt
    const clap_plugin* clapPlugin() const noexcept;
    const clap_host* clapHost() const noexcept;

    // --- GUI (WS-014 b) ---------------------------------------------------------------------------------------------
    /// Extensión clap.gui del plugin; nullptr si no la ofrece. @thread main @owner puntero prestado, misma vida
    /// @blocking no
    const clap_plugin_gui* guiExtension() const noexcept;

    /// Registra la superficie que atiende las peticiones de la GUI (nullptr = ninguna: el host contesta false a
    /// request_resize, request_show y request_hide). @thread main @owner no toma la propiedad @blocking no
    void setGuiClient(ClapGuiClient* client) noexcept;

    /// @thread main @owner puntero prestado @blocking no
    ClapGuiClient* guiClient() const noexcept;

private:
    friend std::unique_ptr<ClapPluginInstance> createClapInstance(std::shared_ptr<ClapLibrary>, PluginDescription,
                                                                  std::string&);
    ClapPluginInstance();

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Crea e inicializa (`create_plugin` + `init`) el plugin `description.ref.uid` del binario y lee puertos y parámetros
/// con el plugin desactivado. nullptr y `error` si falla. @thread main @owner el llamante recibe la instancia y la
/// instancia comparte `library` @blocking sí (llama al plugin)
std::unique_ptr<ClapPluginInstance> createClapInstance(std::shared_ptr<ClapLibrary> library,
                                                       PluginDescription description, std::string& error);

/// La instancia CLAP detrás de un PluginInstance, o nullptr si es de otro tipo. @thread any @owner puntero prestado
/// @blocking rt
ClapPluginInstance* asClapPluginInstance(PluginInstance* instance) noexcept;
} // namespace backlinedsp::plugins_detail
