#pragma once

// PluginInstance y ParameterModel sobre juce::AudioPluginInstance (WS-012): VST3 y AU con el host de JUCE y, en los
// tests, el TestPlugin interno. Sin cabeceras de JUCE aquí (declaración adelantada); sólo los .cpp de core/src/plugins
// y los tests incluyen JUCE. No es API pública.
//
// Sidechain (ADR-0006 §3): con ProcessSetup::sidechainChannels > 0, prepare() activa el segundo bus de entrada del
// plugin con ese ancho y process() entrega al plugin las lanes Sidechain del AudioBlock (las que siguen a las Main),
// que coinciden con el orden de canales de JUCE (bus 0 y después bus 1).
//
// Hilos (ADR-0005): process() es el único método de audio y no asigna ni bloquea (salvo lo que haga el propio plugin y
// el SpinLock interno del host VST3 de JUCE, sin contención con la instancia en el grafo vivo). Lo que el plugin avisa
// desde cualquier hilo (valores, gestos, latencia, lista de parámetros) sólo toca atómicos; main lo recoge con
// ParameterModel::takeUpdates() y con dispatchPendingEvents(), que también llama un temporizador de JUCE cada
// kPluginEventPollIntervalMs mientras haya un PluginEventListener (el común a todos los formatos, WS-014 b).

#include "backlinedsp/plugins/PluginInstance.h"
#include "plugins/HostedPluginInstance.h"

#include <cstdint>
#include <memory>
#include <string>

namespace juce
{
class AudioPluginInstance;
}

namespace backlinedsp::plugins_detail
{
/// Bytes reservados en prepare() para los eventos MIDI que el plugin pueda escribir en un bloque (efectos: ninguno).
inline constexpr int kMidiScratchBytes = 4096;

/// Instancia de plugin JUCE. Se crea con wrapJucePlugin() y se destruye en main.
/// @thread ver métodos @owner como PluginInstance @blocking ver métodos
class JucePluginInstance final : public HostedPluginInstance
{
public:
    ~JucePluginInstance() override;

    JucePluginInstance(const JucePluginInstance&) = delete;
    JucePluginInstance& operator=(const JucePluginInstance&) = delete;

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

    // --- HostedPluginInstance (WS-014 b; antes extensiones internas de WS-012) ----------------------------------
    /// Cola del plugin en segundos (getTailLengthSeconds), leída en prepare() y al cambiar la latencia o la lista.
    /// Infinito = genera sonido sin entrada. @thread any @owner valor @blocking rt
    double tailSeconds() const noexcept override;

    /// Registra el listener (nullptr = ninguno) y arranca o para el temporizador de eventos.
    /// @thread main @owner no toma la propiedad @blocking no
    void setEventListener(PluginEventListener* listener) override;

    /// Entrega en el acto los eventos pendientes (latencia, lista de parámetros). @thread main @owner sin transferencia
    /// @blocking no
    void dispatchPendingEvents() override;

    /// ¿prepare() correcto y sin release() posterior? @thread any @owner valor @blocking rt
    bool isPrepared() const noexcept override;

    /// Formato con el que se preparó (válido si isPrepared()). @thread main @owner valor @blocking no
    ProcessSetup currentSetup() const override;

    /// Duración de la última llamada a getState()/setState(), en microsegundos (para el aviso de kSlowStateCallWarnMs).
    /// @thread main @owner valor @blocking no
    std::int64_t lastStateCallMicros() const noexcept override;

    /// Ventana del motor con el AudioProcessorEditor del plugin (createEditorAndMakeActive) bajo la barra.
    std::unique_ptr<EditorSurface> createEditorSurface(const EditorSurfaceOptions& options, EditorSurfaceClient& client,
                                                       std::string& error) override;

    /// WS-115: crea el editor sin ventana (createEditorAndMakeActive), lee tamaño, límites y escala, y lo destruye.
    std::optional<EditorSize> measureEditor(EditorMeasureStats& stats) override;

    /// Procesador JUCE subyacente (host de editores). @thread main @owner referencia prestada, misma vida @blocking no
    juce::AudioPluginInstance& juceProcessor() noexcept;

private:
    friend std::unique_ptr<JucePluginInstance> wrapJucePlugin(std::unique_ptr<juce::AudioPluginInstance>,
                                                              PluginDescription, std::string);
    JucePluginInstance(std::unique_ptr<juce::AudioPluginInstance> plugin, PluginDescription description,
                       std::string stateCodec);

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Envuelve un procesador JUCE ya creado (sin preparar). `stateCodec` es el `PluginState::codec` que produce y acepta
/// ("juce.vst3", "juce.au"...). nullptr si `plugin` es nulo.
/// @thread main @owner toma la propiedad de `plugin`; el llamante recibe la instancia @blocking no
std::unique_ptr<JucePluginInstance> wrapJucePlugin(std::unique_ptr<juce::AudioPluginInstance> plugin,
                                                   PluginDescription description, std::string stateCodec);

/// La instancia JUCE detrás de un PluginInstance, o nullptr si es de otro tipo (CLAP, mocks).
/// @thread any @owner puntero prestado @blocking rt
JucePluginInstance* asJucePluginInstance(PluginInstance* instance) noexcept;

/// Canales del bus de sidechain que declara un procesador JUCE (PluginDescription::sidechainChannels): el ancho por
/// defecto de su segundo bus de entrada, recortado a 2 (v1 sólo prepara keys mono o estéreo); 0 si no tiene.
/// @thread main o scan (proceso escáner) @owner valor @blocking no
int declaredSidechainChannels(const juce::AudioPluginInstance& plugin);

/// Id estable de un parámetro JUCE a partir de su texto de id: decimal de 32 bits (ParamID de VST3, id de AU) o, si
/// no es numérico (procesadores JUCE internos), hash de 31 bits como el del envoltorio VST3 de JUCE con
/// JUCE_USE_STUDIO_ONE_COMPATIBLE_PARAMETERS. @thread any @owner valor @blocking no
ParamId paramIdFromJuceId(std::string_view juceParameterId) noexcept;
} // namespace backlinedsp::plugins_detail
