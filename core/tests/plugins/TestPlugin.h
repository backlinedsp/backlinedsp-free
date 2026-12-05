#pragma once

// Plugin de prueba interno de WS-012: un juce::AudioPluginInstance propio que se carga por uid a través de un
// PluginFormat de prueba y se envuelve con el mismo JucePluginInstance que VST3/AU. Permite probar parámetros, gestos,
// latencia (inicial y en caliente, desde main o desde el audio), cola, bypass propio, estado y descarga sin plugins
// instalados (CI).
//
// Parámetros (índice: id, tipo):
//   0: 1001 Gain      float -60..+12 dB, texto "x.x dB"
//   1: 1002 Mode      choice Clean/Warm/Hot (discreto, 3 pasos)
//   2: 1003 Enabled   bool
//   3: 1004 Bypass    bool, getBypassParameter()
//   4: 1005 Level     medidor de salida (categoría outputMeter, no automatizable)
//   5: 2001 Band 1 Freq   float 20..20000 Hz, grupo "Band 1"
//   6: "drive" Drive  float 0..1 con id no numérico y nombre que el test puede cambiar
// Audio: salida = entrada retrasada `latency` muestras x ganancia (x1 con Bypass o sin Enabled). Con Options::sidechain
// declara un segundo bus de entrada "Sidechain" (estéreo, inactivo por defecto) y anota el pico de la key.

#include "backlinedsp/plugins/PluginFormat.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::test
{
inline constexpr std::string_view kTestPluginUid = "ws.test.plugin";
inline constexpr std::string_view kTestPluginCodec = "juce.test";
inline constexpr int kTestPluginMaxLatency = 16384;

enum TestParam : int
{
    kGain = 0,
    kMode = 1,
    kEnabled = 2,
    kBypass = 3,
    kLevel = 4,
    kBandFreq = 5,
    kDrive = 6,
    kTestParamCount = 7
};

class TestPlugin final : public juce::AudioPluginInstance
{
public:
    struct Options
    {
        std::string_view stateCodec = kTestPluginCodec; ///< WS-099: "juce.vst3" para exportar como un VST3 real
        int latencyAfterPrepare = 0;                    ///< latencia que fija prepareToPlay (como TDR Nova)
        double tailSeconds = 0.0;
        bool stereoOnly = false;           ///< rechaza el layout mono
        bool reportLevelFromAudio = false; ///< el medidor se actualiza en processBlock (cambio desde el audio)
        bool sidechain = false;            ///< declara bus de sidechain estéreo (segundo bus de entrada)
        int editorWidth = 0;               ///< WS-063: editor de prueba de este tamaño (0 = sin editor)
        int editorHeight = 0;
        bool editorResizable = false; ///< el editor de prueba admite entre 200x150 y 2000x1500
        /// WS-086 (b): el editor pinta un degradado, una rejilla y un bloque cuyo color y posición dependen de
        /// setEditorPattern() (sin esto el editor no pinta nada: sale negro en una captura)
        bool editorPaints = false;
        /// WS-112: parámetros extra 0..1 (ids 3001, 3002…; "Extra n", texto "0.123") que cuentan cada setValue que
        /// les llega (extraValueChanges): un plugin "pesado" como los de 1 100 parámetros de WS-107
        int extraParams = 0;
        /// WS-112: TestPluginFormat::instantiate() tarda esto en main (carga en frío desde disco)
        int instantiateDelayMs = 0;
        /// WS-115: el editor ignora AudioProcessorEditor::setScaleFactor (como un plugin sin escala de contenido)
        bool editorIgnoresScale = false;
        /// WS-115: proporción fija ancho/alto del editor redimensionable (0 = libre)
        double editorAspect = 0.0;
        /// WS-126: editor fijo que acepta la escala de contenido redimensionándose (como un VST3 que llama a
        /// resizeView, sin transformación de JUCE) y, a los editorRevertScaleAfterMs, la deshace (ver RevertScale)
        enum class RevertScale : std::uint8_t
        {
            None,        ///< no la deshace (con revert None la escala va por transformación, lo de WS-115)
            Resize,      ///< vuelve a su tamaño natural con setSize: el host lo ve
            NativeChild, ///< sólo su ventana nativa (una hija Win32 de la del host) crece a tamaño natural, sin avisar
            TopLevel     ///< redimensiona la ventana de nivel superior del host con SetWindowPos, por fuera de JUCE
        };
        RevertScale editorRevertScale = RevertScale::None;
        int editorRevertScaleAfterMs = 200;
        /// WS-249 (a): getStateInformation() tarda esto (como un plugin lento al entregar su estado)
        int stateDelayMs = 0;
        /// WS-249 (a): bytes de relleno (fijos) al final del estado, como un plugin con muestras o IR en su estado;
        /// setStateInformation() los ignora
        int stateExtraBytes = 0;
    };

    explicit TestPlugin(Options options);
    ~TestPlugin() override;

    /// WS-101: mientras sea true, getStateInformation() no entrega nada (estado vacío), como un plugin que falla.
    static void setStateFailure(bool fail) noexcept;

    /// Instancias vivas (comprobación de descarga limpia).
    static int liveInstances() noexcept;

    /// WS-112: veces que alguien preguntó hasEditor() a cualquier TestPlugin (en VST3 real, cada pregunta crea una
    /// vista).
    static int hasEditorCalls() noexcept;

    /// WS-115: editores creados por cualquier TestPlugin (createEditor), para ver si el motor midió o usó la caché.
    static int editorsCreated() noexcept;

    // --- Controles del test ---------------------------------------------------------------------------------------
    void setLatencyFromMainThread(int samples);               ///< como un restartComponent(kLatencyChanged) en main
    void requestLatencyFromAudioThread(int samples) noexcept; ///< se aplica en el siguiente processBlock
    void setTail(double seconds) noexcept;
    void simulateEditorEdit(int index, float normalized); ///< gesto + valor + fin de gesto, como el editor propio
    void beginEditorGesture(int index);
    void endEditorGesture(int index);
    void renameDrive(const juce::String& name); ///< y avisa con parameterInfoChanged
    void announceParameterInfo();               ///< parameterInfoChanged sin cambios reales
    /// WS-086 (b): patrón del editor que pinta (Options::editorPaints); pide repintar al editor si existe. JUCE 8 sólo
    /// repinta una ventana fuera de toda pantalla al mostrarla: los tests ocultan y muestran. @thread main
    void setEditorPattern(int pattern);
    int editorPattern() const noexcept;

    int processCalls() const noexcept;
    /// WS-112: setValue recibidos por los parámetros extra (desde el host, el recall o el editor).
    int extraValueChanges() const noexcept;
    int maxBlockSeen() const noexcept;
    int releaseCalls() const noexcept;
    int rejectedStates() const noexcept;
    float lastKeyPeak() const noexcept;   ///< pico de las lanes de sidechain en el último processBlock
    int lastKeyChannels() const noexcept; ///< canales del bus de sidechain activos en el último processBlock
    std::string notes;                    ///< estado que no es un parámetro (blob opaco)

    juce::AudioParameterFloat& gain() noexcept;

    // --- juce::AudioPluginInstance ---------------------------------------------------------------------------------
    void fillInPluginDescription(juce::PluginDescription& description) const override;
    const juce::String getName() const override;
    void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override;
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    double getTailLengthSeconds() const override;
    bool acceptsMidi() const override;
    bool producesMidi() const override;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& name) override;
    void getStateInformation(juce::MemoryBlock& destination) override;
    void setStateInformation(const void* data, int sizeInBytes) override;
    juce::AudioProcessorParameter* getBypassParameter() const override;

private:
    class DriveParameter;
    class ExtraParameter; // WS-112

    static BusesProperties makeBuses(const Options& options); ///< BusesProperties es protegido en AudioProcessor

    Options options_;
    juce::AudioParameterFloat* gain_ = nullptr;
    juce::AudioParameterChoice* mode_ = nullptr;
    juce::AudioParameterBool* enabled_ = nullptr;
    juce::AudioParameterBool* bypass_ = nullptr;
    juce::AudioParameterFloat* level_ = nullptr;
    DriveParameter* drive_ = nullptr;

    std::vector<std::vector<float>> delay_; ///< una línea por canal, reservada en prepareToPlay
    int writeIndex_ = 0;
    std::atomic<int> requestedLatency_{-1};
    std::atomic<double> tail_{0.0};
    std::atomic<int> processCalls_{0};
    std::atomic<int> maxBlockSeen_{0};
    std::atomic<int> releaseCalls_{0};
    std::atomic<int> rejectedStates_{0};
    std::atomic<float> lastKeyPeak_{0.0f};
    std::atomic<int> lastKeyChannels_{0};
    std::atomic<int> editorPattern_{0};     ///< WS-086 (b)
    std::atomic<int> extraValueChanges_{0}; ///< WS-112
    std::vector<char> stateFiller_;         ///< WS-249 (a): Options::stateExtraBytes (sólo main)
};

/// PluginFormat de prueba: sólo conoce kTestPluginUid. Resuelve dentro de la llamada (como VST3).
class TestPluginFormat final : public PluginFormat
{
public:
    explicit TestPluginFormat(PluginFormatId formatId = PluginFormatId::Vst3, TestPlugin::Options options = {});

    PluginFormatId id() const noexcept override;
    std::vector<std::filesystem::path> defaultSearchPaths() const override;
    std::vector<PluginDescription> describeFile(const std::filesystem::path& file) override;
    void instantiate(const PluginDescription& description, const ProcessSetup& setup,
                     InstantiateCallback done) override;

    TestPlugin::Options options;
    TestPlugin* lastCreated = nullptr; ///< prestado; válido mientras viva la instancia

private:
    PluginFormatId id_;
};

/// Descripción con la que se carga el TestPlugin.
PluginDescription testPluginDescription();

/// WS-126: veces que un editor de prueba con Options::editorRevertScale deshizo la escala (todas las instancias).
int testEditorScaleReverts() noexcept;
} // namespace backlinedsp::test
