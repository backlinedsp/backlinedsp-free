#include "TestPlugin.h"

#include "plugins/JucePluginInstance.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
#include <thread>

#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace backlinedsp::test
{
namespace
{
std::atomic<int> gLiveInstances{0};
std::atomic<int> gHasEditorCalls{0}; // WS-112
std::atomic<int> gEditorsCreated{0}; // WS-115

constexpr int kStateMagic = 0x50545357; // "WSTP"
constexpr int kStateVersion = 1;

float parseLeadingNumber(const juce::String& text)
{
    const auto trimmed = text.trim();
    if (trimmed.isEmpty() || !(juce::CharacterFunctions::isDigit(trimmed[0]) || trimmed[0] == '-' || trimmed[0] == '+'))
        return std::numeric_limits<float>::quiet_NaN(); // el host lo traduce a "no sé convertirlo"
    return trimmed.getFloatValue();
}
} // namespace

class TestPlugin::DriveParameter final : public juce::AudioParameterFloat
{
public:
    DriveParameter() : AudioParameterFloat(juce::ParameterID{"drive", 1}, "Drive", {0.0f, 1.0f}, 0.25f)
    {
    }

    juce::String getName(int maximumStringLength) const override
    {
        return name_.substring(0, maximumStringLength);
    }

    juce::String name_{"Drive"};
};

/// WS-112: parámetro extra que cuenta cada setValue (JUCE llama a valueChanged() en cada uno).
class TestPlugin::ExtraParameter final : public juce::AudioParameterFloat
{
public:
    ExtraParameter(int number, std::atomic<int>& changes)
        : AudioParameterFloat(juce::ParameterID{juce::String(3000 + number), 1}, "Extra " + juce::String(number),
                              juce::NormalisableRange<float>(0.0f, 1.0f), 0.5f,
                              juce::AudioParameterFloatAttributes().withStringFromValueFunction(
                                  [](float v, int) { return juce::String(v, 3); })),
          changes_(changes)
    {
    }

protected:
    void valueChanged(float) override
    {
        changes_.fetch_add(1, std::memory_order_relaxed);
    }

private:
    std::atomic<int>& changes_;
};

auto TestPlugin::makeBuses(const Options& options) -> BusesProperties
{
    auto buses = BusesProperties()
                     .withInput("In", juce::AudioChannelSet::stereo(), true)
                     .withOutput("Out", juce::AudioChannelSet::stereo(), true);
    if (options.sidechain)
        buses = buses.withInput("Sidechain", juce::AudioChannelSet::stereo(), false); // como un aux de VST3
    return buses;
}

TestPlugin::TestPlugin(Options options) : AudioPluginInstance(makeBuses(options)), options_(options)
{
    ++gLiveInstances;
    tail_.store(options.tailSeconds);

    auto gain = std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"1001", 1}, "Gain", juce::NormalisableRange<float>(-60.0f, 12.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes()
            .withLabel("dB")
            .withStringFromValueFunction([](float value, int) { return juce::String(value, 1) + " dB"; })
            .withValueFromStringFunction(parseLeadingNumber));
    gain_ = gain.get();
    AudioProcessor::addParameter(gain.release());

    auto mode = std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"1002", 1}, "Mode",
                                                             juce::StringArray{"Clean", "Warm", "Hot"}, 0);
    mode_ = mode.get();
    AudioProcessor::addParameter(mode.release());

    auto enabled = std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"1003", 1}, "Enabled", true);
    enabled_ = enabled.get();
    AudioProcessor::addParameter(enabled.release());

    auto bypass = std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"1004", 1}, "Bypass", false);
    bypass_ = bypass.get();
    AudioProcessor::addParameter(bypass.release());

    auto level = std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"1005", 1}, "Level", juce::NormalisableRange<float>(0.0f, 1.0f), 0.0f,
        juce::AudioParameterFloatAttributes()
            .withCategory(juce::AudioProcessorParameter::outputMeter)
            .withAutomatable(false));
    level_ = level.get();
    AudioProcessor::addParameter(level.release());

    AudioProcessor::addParameterGroup(std::make_unique<juce::AudioProcessorParameterGroup>(
        "band1", "Band 1", "|",
        std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"2001", 1}, "Band 1 Freq",
                                                    juce::NormalisableRange<float>(20.0f, 20000.0f, 0.0f, 0.3f),
                                                    1000.0f, juce::AudioParameterFloatAttributes().withLabel("Hz"))));

    auto drive = std::make_unique<DriveParameter>();
    drive_ = drive.get();
    AudioProcessor::addParameter(drive.release());

    for (int i = 1; i <= options.extraParams; ++i) // WS-112
        AudioProcessor::addParameter(std::make_unique<ExtraParameter>(i, extraValueChanges_).release());
    extraValueChanges_.store(0); // los valores iniciales no cuentan
}

int TestPlugin::extraValueChanges() const noexcept
{
    return extraValueChanges_.load(std::memory_order_relaxed);
}

TestPlugin::~TestPlugin()
{
    --gLiveInstances;
}

int TestPlugin::liveInstances() noexcept
{
    return gLiveInstances.load();
}

void TestPlugin::setLatencyFromMainThread(int samples)
{
    setLatencySamples(samples);
}

void TestPlugin::requestLatencyFromAudioThread(int samples) noexcept
{
    requestedLatency_.store(samples);
}

void TestPlugin::setTail(double seconds) noexcept
{
    tail_.store(seconds);
}

void TestPlugin::simulateEditorEdit(int index, float normalized)
{
    auto* parameter = getParameters()[index];
    parameter->beginChangeGesture();
    parameter->setValueNotifyingHost(normalized);
    parameter->endChangeGesture();
}

void TestPlugin::beginEditorGesture(int index)
{
    getParameters()[index]->beginChangeGesture();
}

void TestPlugin::endEditorGesture(int index)
{
    getParameters()[index]->endChangeGesture();
}

void TestPlugin::renameDrive(const juce::String& name)
{
    drive_->name_ = name;
    announceParameterInfo();
}

void TestPlugin::announceParameterInfo()
{
    updateHostDisplay(ChangeDetails().withParameterInfoChanged(true));
}

int TestPlugin::processCalls() const noexcept
{
    return processCalls_.load();
}

int TestPlugin::maxBlockSeen() const noexcept
{
    return maxBlockSeen_.load();
}

int TestPlugin::releaseCalls() const noexcept
{
    return releaseCalls_.load();
}

int TestPlugin::rejectedStates() const noexcept
{
    return rejectedStates_.load();
}

float TestPlugin::lastKeyPeak() const noexcept
{
    return lastKeyPeak_.load();
}

int TestPlugin::lastKeyChannels() const noexcept
{
    return lastKeyChannels_.load();
}

juce::AudioParameterFloat& TestPlugin::gain() noexcept
{
    return *gain_;
}

void TestPlugin::fillInPluginDescription(juce::PluginDescription& description) const
{
    description.name = "WS TestPlugin";
    description.descriptiveName = description.name;
    description.pluginFormatName = "Internal";
    description.manufacturerName = "BacklineDSP";
    description.version = "1.0.0";
    description.fileOrIdentifier = juce::String(kTestPluginUid.data(), kTestPluginUid.size());
    description.uniqueId = 0x57535450;
    description.numInputChannels = 2;
    description.numOutputChannels = 2;
    description.isInstrument = false;
}

const juce::String TestPlugin::getName() const
{
    return "WS TestPlugin";
}

void TestPlugin::prepareToPlay(double, int maximumExpectedSamplesPerBlock)
{
    const auto length = static_cast<std::size_t>(kTestPluginMaxLatency + std::max(1, maximumExpectedSamplesPerBlock));
    delay_.assign(static_cast<std::size_t>(std::max(getTotalNumInputChannels(), getTotalNumOutputChannels())),
                  std::vector<float>(length, 0.0f));
    writeIndex_ = 0;
    setLatencySamples(options_.latencyAfterPrepare);
}

void TestPlugin::releaseResources()
{
    ++releaseCalls_;
    delay_.clear();
}

void TestPlugin::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    ++processCalls_;
    const int numSamples = buffer.getNumSamples();
    if (numSamples > maxBlockSeen_.load())
        maxBlockSeen_.store(numSamples);

    // Cambio de latencia desde el hilo de audio: JUCE avisa a los listeners en este mismo hilo.
    if (const int requested = requestedLatency_.exchange(-1); requested >= 0)
        setLatencySamples(std::clamp(requested, 0, kTestPluginMaxLatency));

    // Key de sidechain: canales del bus 1 en el buffer de JUCE (después de los del bus principal).
    const int keyChannels = getBusCount(true) > 1 ? getChannelCountOfBus(true, 1) : 0;
    float keyPeak = 0.0f;
    if (keyChannels > 0)
    {
        const int firstKey = getChannelIndexInProcessBlockBuffer(true, 1, 0);
        for (int ch = firstKey; ch < std::min(firstKey + keyChannels, buffer.getNumChannels()); ++ch)
            keyPeak = std::max(keyPeak, buffer.getMagnitude(ch, 0, numSamples));
    }
    lastKeyPeak_.store(keyPeak);
    lastKeyChannels_.store(keyChannels);

    const int latency = getLatencySamples();
    const bool dry = bypass_->get() || !enabled_->get();
    const float gainLinear = dry ? 1.0f : juce::Decibels::decibelsToGain(gain_->get(), -60.0f);
    // Sólo las salidas del bus principal; la key no se mezcla en la salida.
    const int channels =
        std::min({buffer.getNumChannels(), getMainBusNumOutputChannels(), static_cast<int>(delay_.size())});
    float peak = 0.0f;
    int writeIndex = writeIndex_;
    for (int ch = 0; ch < channels; ++ch)
    {
        auto& line = delay_[static_cast<std::size_t>(ch)];
        const int size = static_cast<int>(line.size());
        auto* data = buffer.getWritePointer(ch);
        writeIndex = writeIndex_;
        for (int i = 0; i < numSamples; ++i)
        {
            line[static_cast<std::size_t>(writeIndex)] = data[i];
            const int readIndex = (writeIndex - latency + size) % size;
            data[i] = line[static_cast<std::size_t>(readIndex)] * gainLinear;
            peak = std::max(peak, std::abs(data[i]));
            writeIndex = (writeIndex + 1) % size;
        }
    }
    writeIndex_ = writeIndex;

    if (options_.reportLevelFromAudio)
        level_->setValueNotifyingHost(std::min(1.0f, peak)); // cambio del plugin desde el hilo de audio
}

bool TestPlugin::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    if (in != out)
        return false;
    if (layouts.inputBuses.size() > 1)
    {
        const auto key = layouts.getChannelSet(true, 1);
        if (!key.isDisabled() && key != juce::AudioChannelSet::mono() && key != juce::AudioChannelSet::stereo())
            return false;
    }
    if (out == juce::AudioChannelSet::stereo())
        return true;
    return !options_.stereoOnly && out == juce::AudioChannelSet::mono();
}

double TestPlugin::getTailLengthSeconds() const
{
    return tail_.load();
}

bool TestPlugin::acceptsMidi() const
{
    return false;
}

bool TestPlugin::producesMidi() const
{
    return false;
}

namespace
{
/// Editor de prueba (WS-063): un componente vacío del tamaño pedido, fijo o redimensionable. WS-086 (b): con
/// Options::editorPaints pinta un degradado, una rejilla y un bloque que cambia con TestPlugin::setEditorPattern().
class TestEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    using RevertScale = TestPlugin::Options::RevertScale;

    TestEditor(TestPlugin& processor, int width, int height, bool resizable, bool paints, bool ignoresScale,
               double aspect, RevertScale revert = RevertScale::None, int revertAfterMs = 0)
        : juce::AudioProcessorEditor(processor), plugin_(processor), paints_(paints), ignoresScale_(ignoresScale),
          revert_(revert), revertAfterMs_(revertAfterMs), naturalWidth_(width), naturalHeight_(height)
    {
        if (resizable)
            setResizeLimits(200, 150, 2000, 1500);
        setResizable(resizable, false);
        if (resizable && aspect > 0.0) // WS-115
            getConstrainer()->setFixedAspectRatio(aspect);
        setOpaque(paints);
        setSize(width, height);
    }

    ~TestEditor() override
    {
        stopTimer();
#if JUCE_WINDOWS
        if (nativeChild_ != nullptr && IsWindow(nativeChild_) != 0)
            DestroyWindow(nativeChild_);
#endif
    }

    /// WS-115: con Options::editorIgnoresScale, como un plugin sin escala de contenido. WS-126: con
    /// Options::editorRevertScale, la acepta redimensionándose y la deshace a los editorRevertScaleAfterMs.
    void setScaleFactor(float scale) override
    {
        if (revert_ != RevertScale::None)
        {
            stopTimer();
            setSize(juce::roundToInt(naturalWidth_ * scale), juce::roundToInt(naturalHeight_ * scale));
            if (scale != 1.0f)
                startTimer(std::max(1, revertAfterMs_));
            return;
        }
        if (!ignoresScale_)
            juce::AudioProcessorEditor::setScaleFactor(scale);
    }

    /// WS-126: veces que deshizo la escala.
    static int reverts() noexcept
    {
        return revertCount().load();
    }

    void paint(juce::Graphics& g) override
    {
        if (!paints_)
            return;
        const int pattern = plugin_.editorPattern();
        if (pattern < 0) // WS-120: editor de un solo color (negro), como los que PrintWindow devuelve sin contenido
        {
            g.fillAll(juce::Colours::black);
            return;
        }
        const auto area = getLocalBounds().toFloat();
        const auto hue = static_cast<float>((pattern * 37) % 100) / 100.0f;
        g.setGradientFill(juce::ColourGradient(juce::Colour::fromHSV(hue, 0.7f, 0.9f, 1.0f), area.getTopLeft(),
                                               juce::Colour::fromHSV(hue + 0.5f, 0.6f, 0.3f, 1.0f),
                                               area.getBottomRight(), false));
        g.fillAll();
        g.setColour(juce::Colours::white.withAlpha(0.6f));
        for (int x = 0; x < getWidth(); x += 40)
            g.drawVerticalLine(x, 0.0f, area.getHeight());
        for (int y = 0; y < getHeight(); y += 40)
            g.drawHorizontalLine(y, 0.0f, area.getWidth());
        // Bloque que se mueve con el patrón: cambia la firma de la captura aunque el tono se repita.
        const int cells = 4;
        const int cell = pattern % (cells * cells);
        const float w = area.getWidth() / cells;
        const float h = area.getHeight() / cells;
        g.setColour(juce::Colours::yellow);
        g.fillRect(
            juce::Rectangle<float>(w * static_cast<float>(cell % cells), h * static_cast<float>(cell / cells), w, h)
                .reduced(4.0f));
        g.setColour(juce::Colours::black);
        g.setFont(juce::FontOptions(18.0f));
        g.drawText("WS TestPlugin " + juce::String(pattern), getLocalBounds().removeFromBottom(30),
                   juce::Justification::centred);
    }

private:
    static std::atomic<int>& revertCount() noexcept
    {
        static std::atomic<int> count{0};
        return count;
    }

    /// WS-126: deshace la escala como lo hacen algunos plugins reales, un rato después de aceptarla.
    void timerCallback() override
    {
        stopTimer();
        revertCount().fetch_add(1);
        switch (revert_)
        {
        case RevertScale::Resize:
            setSize(naturalWidth_, naturalHeight_); // el host lo ve (resizeView)
            break;
        case RevertScale::NativeChild:
        case RevertScale::TopLevel:
#if JUCE_WINDOWS
            if (auto* peer = getPeer())
            {
                auto* top = static_cast<HWND>(peer->getNativeHandle());
                const double factor = peer->getPlatformScaleFactor();
                const int width = juce::roundToInt(naturalWidth_ * factor);
                const int height = juce::roundToInt(naturalHeight_ * factor);
                if (revert_ == RevertScale::NativeChild)
                {
                    // Su «vista» nativa vuelve a tamaño natural; JUCE (y el host) siguen creyendo el tamaño escalado.
                    const auto at = (peer->getAreaCoveredBy(*this).toDouble() * factor).toNearestInt();
                    if (nativeChild_ == nullptr)
                        nativeChild_ =
                            CreateWindowExW(0, L"STATIC", nullptr, WS_CHILD | WS_VISIBLE, at.getX(), at.getY(), width,
                                            height, top, nullptr, GetModuleHandleW(nullptr), nullptr);
                    else
                        SetWindowPos(nativeChild_, nullptr, at.getX(), at.getY(), width, height,
                                     SWP_NOZORDER | SWP_NOACTIVATE);
                }
                else
                {
                    // Redimensiona la ventana de nivel superior del host a su tamaño natural, sin pasar por JUCE.
                    SetWindowPos(GetAncestor(top, GA_ROOT), nullptr, 0, 0, width, height,
                                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                }
            }
#endif
            break;
        case RevertScale::None:
            break;
        }
    }

    TestPlugin& plugin_;
    bool paints_ = false;
    bool ignoresScale_ = false;
    RevertScale revert_ = RevertScale::None; ///< WS-126
    int revertAfterMs_ = 0;
    int naturalWidth_ = 0;
    int naturalHeight_ = 0;
#if JUCE_WINDOWS
    HWND nativeChild_ = nullptr;
#endif
};
} // namespace

int testEditorScaleReverts() noexcept
{
    return TestEditor::reverts();
}

juce::AudioProcessorEditor* TestPlugin::createEditor()
{
    if (!hasEditor())
        return nullptr;
    gEditorsCreated.fetch_add(1); // WS-115
    return new TestEditor(*this, options_.editorWidth, options_.editorHeight, options_.editorResizable,
                          options_.editorPaints, options_.editorIgnoresScale, options_.editorAspect,
                          options_.editorRevertScale, options_.editorRevertScaleAfterMs);
}

void TestPlugin::setEditorPattern(int pattern)
{
    editorPattern_.store(pattern);
    if (auto* editor = getActiveEditor())
        editor->repaint();
}

int TestPlugin::editorPattern() const noexcept
{
    return editorPattern_.load();
}

bool TestPlugin::hasEditor() const
{
    gHasEditorCalls.fetch_add(1); // WS-112
    return options_.editorWidth > 0 && options_.editorHeight > 0;
}

int TestPlugin::editorsCreated() noexcept
{
    return gEditorsCreated.load(); // WS-115
}

int TestPlugin::hasEditorCalls() noexcept
{
    return gHasEditorCalls.load(); // WS-112
}

int TestPlugin::getNumPrograms()
{
    return 1;
}

int TestPlugin::getCurrentProgram()
{
    return 0;
}

void TestPlugin::setCurrentProgram(int)
{
}

const juce::String TestPlugin::getProgramName(int)
{
    return {};
}

void TestPlugin::changeProgramName(int, const juce::String&)
{
}

namespace
{
std::atomic<bool> gStateFailure{false};
}

void TestPlugin::setStateFailure(bool fail) noexcept
{
    gStateFailure.store(fail);
}

void TestPlugin::getStateInformation(juce::MemoryBlock& destination)
{
    if (gStateFailure.load())
        return;
    if (options_.stateDelayMs > 0) // WS-249 (a): un plugin lento al entregar su estado
        std::this_thread::sleep_for(std::chrono::milliseconds(options_.stateDelayMs));
    juce::MemoryOutputStream stream(destination, false);
    stream.writeInt(kStateMagic);
    stream.writeInt(kStateVersion);
    const auto& parameters = getParameters();
    stream.writeInt(parameters.size());
    for (auto* parameter : parameters)
        stream.writeFloat(parameter->getValue());
    stream.writeString(juce::String::fromUTF8(notes.c_str()));
    if (options_.stateExtraBytes > 0) // WS-249 (a): estado grande (muestras, IR); relleno fijo que setState ignora
    {
        if (stateFiller_.size() != static_cast<std::size_t>(options_.stateExtraBytes))
        {
            stateFiller_.resize(static_cast<std::size_t>(options_.stateExtraBytes));
            for (std::size_t i = 0; i < stateFiller_.size(); ++i)
                stateFiller_[i] = static_cast<char>((i * 131u + 7u) & 0xFFu);
        }
        stream.write(stateFiller_.data(), stateFiller_.size());
    }
}

void TestPlugin::setStateInformation(const void* data, int sizeInBytes)
{
    juce::MemoryInputStream stream(data, static_cast<std::size_t>(sizeInBytes), false);
    if (stream.readInt() != kStateMagic || stream.readInt() != kStateVersion)
    {
        ++rejectedStates_;
        return;
    }
    const auto& parameters = getParameters();
    const int count = stream.readInt();
    if (count != parameters.size())
    {
        ++rejectedStates_;
        return;
    }
    for (auto* parameter : parameters)
        parameter->setValueNotifyingHost(stream.readFloat()); // como el host VST3 de JUCE al restaurar
    notes = stream.readString().toStdString();
}

juce::AudioProcessorParameter* TestPlugin::getBypassParameter() const
{
    return bypass_;
}

//======================================================================================================================
TestPluginFormat::TestPluginFormat(PluginFormatId formatId, TestPlugin::Options optionsIn)
    : options(optionsIn), id_(formatId)
{
}

PluginFormatId TestPluginFormat::id() const noexcept
{
    return id_;
}

std::vector<std::filesystem::path> TestPluginFormat::defaultSearchPaths() const
{
    return {};
}

std::vector<PluginDescription> TestPluginFormat::describeFile(const std::filesystem::path& file)
{
    if (file.filename() != "ws-test-plugin")
        return {};
    auto description = testPluginDescription();
    description.ref.format = id_;
    description.sidechainChannels = options.sidechain ? 2 : 0;
    return {description};
}

void TestPluginFormat::instantiate(const PluginDescription& description, const ProcessSetup&, InstantiateCallback done)
{
    if (description.ref.uid != kTestPluginUid)
    {
        done(nullptr, "plugin.loadFailed: uid desconocido para el formato de prueba");
        return;
    }
    if (options.instantiateDelayMs > 0) // WS-112: carga en frío
        std::this_thread::sleep_for(std::chrono::milliseconds(options.instantiateDelayMs));
    auto plugin = std::make_unique<TestPlugin>(options);
    lastCreated = plugin.get();
    done(plugins_detail::wrapJucePlugin(std::move(plugin), description, std::string(options.stateCodec)), {});
}

PluginDescription testPluginDescription()
{
    PluginDescription description;
    description.ref.format = PluginFormatId::Vst3;
    description.ref.uid = std::string(kTestPluginUid);
    description.ref.name = "WS TestPlugin";
    description.ref.vendor = "BacklineDSP";
    description.ref.version = "1.0.0";
    description.category = "Fx|Test";
    description.numInputs = 2;
    description.numOutputs = 2;
    return description;
}
} // namespace backlinedsp::test
