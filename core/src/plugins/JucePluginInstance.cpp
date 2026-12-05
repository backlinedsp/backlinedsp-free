#include "plugins/JucePluginInstance.h"

#include "plugins/EditorWindow.h"
#include "plugins/ParamStateTable.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstring>
#include <exception> // WS-264 (b)
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace backlinedsp::plugins_detail
{
namespace
{
constexpr int kMaxTextLength = 1024;

std::string toStd(const juce::String& text)
{
    return text.toStdString();
}

float clampUnit(float value) noexcept
{
    if (!(value >= 0.0f)) // también NaN
        return 0.0f;
    return value > 1.0f ? 1.0f : value;
}

float quantize(int numSteps, float value) noexcept
{
    value = clampUnit(value);
    if (numSteps >= 2)
    {
        const auto intervals = static_cast<float>(numSteps - 1);
        value = std::round(value * intervals) / intervals;
    }
    return value;
}

bool isMeterCategory(juce::AudioProcessorParameter::Category category) noexcept
{
    return (static_cast<int>(category) >> 16) == 2; // inputMeter, outputMeter, ...GainReductionMeter, analysisMeter
}

std::int64_t microsSince(std::chrono::steady_clock::time_point start) noexcept
{
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
}

/// WS-115: lado del cuadrado con el que se sondean los límites de un editor redimensionable (checkBounds); si el
/// editor lo acepta tal cual, no tiene máximo.
constexpr int kEditorProbeHuge = 16384;

/// WS-115: tamaño visible del editor: con la escala de contenido de JUCE (transformación, editores JUCE internos) el
/// componente conserva su tamaño y lo que cambia es lo que ocupa; con VST3 el propio editor cambia de tamaño.
juce::Point<int> visibleSizeOf(const juce::AudioProcessorEditor& editor)
{
    if (!editor.isTransformed())
        return {editor.getWidth(), editor.getHeight()};
    const auto transform = editor.getTransform();
    return {juce::roundToInt(editor.getWidth() * std::abs(transform.mat00)),
            juce::roundToInt(editor.getHeight() * std::abs(transform.mat11))};
}

/// WS-115: límites de un editor redimensionable sondeando su constrainer (en VST3, el checkSizeConstraint del plugin;
/// en JUCE, mínimos, máximos y proporción). Sin constrainer: mínimo 1 y sin máximo.
void probeLimits(juce::AudioProcessorEditor& editor, EditorSize& size)
{
    size.minWidth = 1;
    size.minHeight = 1;
    size.maxWidth = 0;
    size.maxHeight = 0;
    auto* constrainer = editor.getConstrainer();
    if (constrainer == nullptr)
        return;
    const auto current = editor.getBounds();
    juce::Rectangle<int> tiny(0, 0, 1, 1);
    constrainer->checkBounds(tiny, current, {}, false, false, false, false);
    juce::Rectangle<int> huge(0, 0, kEditorProbeHuge, kEditorProbeHuge);
    constrainer->checkBounds(huge, current, {}, false, false, false, false);
    size.minWidth = std::max(1, tiny.getWidth());
    size.minHeight = std::max(1, tiny.getHeight());
    size.maxWidth = huge.getWidth() >= kEditorProbeHuge ? 0 : huge.getWidth();
    size.maxHeight = huge.getHeight() >= kEditorProbeHuge ? 0 : huge.getHeight();
}

/// Cuerpo de la ventana de editor con el AudioProcessorEditor del plugin (WS-012). El editor JUCE incrusta la vista
/// nativa del plugin al mostrarse (VST3PluginWindow::componentVisibilityChanged); el cuerpo sigue su tamaño visible.
/// WS-115: escala de contenido con AudioProcessorEditor::setScaleFactor (VST3: IPlugViewContentScaleSupport, y el
/// editor toma el tamaño que da el plugin; JUCE interno: transformación).
class JuceEditorBody final : public EditorBody, private juce::ComponentListener
{
public:
    explicit JuceEditorBody(std::unique_ptr<juce::AudioProcessorEditor> editor) : editor_(std::move(editor))
    {
        const auto size = visibleSizeOf(*editor_);
        naturalWidth_ = size.x;
        naturalHeight_ = size.y;
        // Límites una vez (en VST3 cada sondeo llama al plugin); el tamaño natural se sigue después.
        limits_.resizable = editor_->isResizable();
        if (limits_.resizable)
            probeLimits(*editor_, limits_);
        addAndMakeVisible(*editor_);
        editor_->addComponentListener(this);
        fitToEditor();
    }

    ~JuceEditorBody() override
    {
        editor_->removeComponentListener(this);
        // El anfitrión que usa createEditorAndMakeActive() debe avisar de que lo destruye; si no, el procesador
        // conserva un puntero colgante y no vuelve a crear el editor tras cerrar la ventana (WS-063).
        if (auto* processor = editor_->getAudioProcessor())
            processor->editorBeingDeleted(editor_.get());
        editor_.reset(); // el editor (y su vista nativa) se destruye aquí, con la ventana aún viva
    }

    bool attach(juce::Component&, std::string&) override
    {
        return true;
    }

    EditorResizeResult resizeContent(int width, int height) override
    {
        if (!editor_->isResizable())
            return {false, getWidth(), getHeight()};
        if (auto* constrainer = editor_->getConstrainer())
        {
            // WS-115: con proporción fija (editores JUCE), el mayor tamaño con esa proporción dentro del pedido.
            if (const double aspect = constrainer->getFixedAspectRatio(); aspect > 0.0 && width > 0 && height > 0)
            {
                if (static_cast<double>(width) / height > aspect)
                    width = juce::roundToInt(height * aspect);
                else
                    height = juce::roundToInt(width / aspect);
            }
            width = std::clamp(width, constrainer->getMinimumWidth(), constrainer->getMaximumWidth());
            height = std::clamp(height, constrainer->getMinimumHeight(), constrainer->getMaximumHeight());
        }
        editor_->setSize(width, height); // el editor puede corregirlo (VST3 checkSizeConstraint)
        return {true, getWidth(), getHeight()};
    }

    EditorSurfaceInfo info() const override
    {
        EditorSurfaceInfo info;
        info.api = "juce";
        info.resizable = editor_->isResizable();
        if (const auto* peer = getPeer())
            info.scale = peer->getPlatformScaleFactor(); // escala de la pantalla de la ventana
        info.contentWidth = getWidth();
        info.contentHeight = getHeight();
        info.contentScale = scale_;
        for (const auto& line : trace_) // WS-126
            info.scaleTrace += (info.scaleTrace.empty() ? "" : "; ") + line;
        return info;
    }

    bool setContentScale(double scale) override
    {
        const auto before = visibleSizeOf(*editor_);
        {
            const juce::ScopedValueSetter<bool> scaling(scaling_, true);
            editor_->setScaleFactor(static_cast<float>(scale));
            fitToEditor();
        }
        const auto after = visibleSizeOf(*editor_);
        const bool changed = scaleChangedSize(before.x, before.y, after.x, after.y);
        record("setContentScale(" + juce::String(scale, 2).toStdString() + "): visible " + sizeText(before) + " -> " +
               sizeText(after) + (changed || scale == 1.0 ? ", aceptada" : ", ignorada"));
        if (scale != 1.0)
            scaleWorks_ = changed; // la prueba real: el plugin la aplica o la ignora
        if (changed || scale == 1.0)
        {
            scale_ = scale;
        }
        else
        {
            const juce::ScopedValueSetter<bool> scaling(scaling_, true);
            editor_->setScaleFactor(static_cast<float>(scale_)); // la ignora: que el editor no guarde la pedida
            fitToEditor();
        }
        return changed;
    }

    double contentScale() const override
    {
        return scale_;
    }

    bool scaleReverted() const override
    {
        return reverted_;
    }

    /// WS-115: el plugin deshizo la escala: JUCE vuelve a comunicarle 1 (la de la pantalla).
    void resetContentScale()
    {
        const juce::ScopedValueSetter<bool> scaling(scaling_, true);
        editor_->setScaleFactor(1.0f);
        fitToEditor();
    }

    EditorSizeReport editorSize() const override
    {
        EditorSizeReport report;
        report.size.width = naturalWidth_;
        report.size.height = naturalHeight_;
        report.size.resizable = limits_.resizable;
        if (report.size.resizable)
        {
            report.size.minWidth = limits_.minWidth;
            report.size.minHeight = limits_.minHeight;
            report.size.maxWidth = limits_.maxWidth;
            report.size.maxHeight = limits_.maxHeight;
        }
        else
        {
            report.size.minWidth = report.size.maxWidth = naturalWidth_;
            report.size.minHeight = report.size.maxHeight = naturalHeight_;
        }
        report.size.scalable = scaleWorks_.value_or(false);
        report.scalableKnown = scaleWorks_.has_value();
        return report;
    }

private:
    void componentMovedOrResized(juce::Component& component, bool, bool wasResized) override
    {
        if (&component == editor_.get() && wasResized)
            fitToEditor();
    }

    void fitToEditor()
    {
        const auto size = visibleSizeOf(*editor_);
        // Un editor fijo que cambia de tamaño por su cuenta: a escala 1, es su opción de tamaño propia (tamaño natural
        // nuevo); con escala, si vuelve a su tamaño natural es que la deshizo (algunos plugins la aplican sólo antes de
        // incrustarse y al mostrarse vuelven a la de la pantalla): se da por ignorada. El de uno redimensionable es el
        // inicial (el host lo redimensiona al ajustarlo).
        if (!scaling_)
            record("el editor pide " + sizeText(size) + " con la escala " + juce::String(scale_, 2).toStdString() +
                   " aplicada (natural " + std::to_string(naturalWidth_) + "x" + std::to_string(naturalHeight_) + ")");
        if (!scaling_ && !limits_.resizable && naturalWidth_ > 0)
        {
            if (editor_
                    ->isTransformed()) // editor JUCE interno: la escala es la transformación, el tamaño es el natural
            {
                naturalWidth_ = editor_->getWidth();
                naturalHeight_ = editor_->getHeight();
            }
            else if (scale_ == 1.0)
            {
                naturalWidth_ = size.x;
                naturalHeight_ = size.y;
            }
            else if (const double ratio = static_cast<double>(size.x) / naturalWidth_; std::abs(ratio - 1.0) < 0.02)
            {
                scale_ = 1.0;
                scaleWorks_ = false;
                reverted_ = true; // el host recrea la ventana sin escala (scaleReverted)
                record("escala deshecha: vuelve a su tamaño natural");
                // Que JUCE y el plugin vuelvan a coincidir (escala de contenido 1, la de la pantalla): si no, algunos
                // dejan su vista interna al tamaño escalado dentro del natural (UA). En un mensaje posterior: esto
                // llega dentro del redimensionado que avisa el plugin.
                juce::MessageManager::callAsync(
                    [safe = juce::Component::SafePointer<JuceEditorBody>(this)]
                    {
                        if (auto* body = safe.getComponent())
                            body->resetContentScale();
                    });
            }
            else
                scale_ = std::round(ratio * 100.0) / 100.0; // la aplicó a su manera (pasos propios)
        }
        setSize(size.x, size.y);
    }

    static std::string sizeText(juce::Point<int> size)
    {
        return std::to_string(size.x) + "x" + std::to_string(size.y);
    }

    /// WS-126 (diagnóstico, ver EditorSurfaceInfo::scaleTrace): como mucho kTraceLines líneas, las últimas.
    void record(std::string line)
    {
        static constexpr std::size_t kTraceLines = 24;
        const auto elapsed = juce::Time::getMillisecondCounter() - createdAt_;
        trace_.push_back("t+" + std::to_string(elapsed) + " ms " + std::move(line));
        if (trace_.size() > kTraceLines)
            trace_.erase(trace_.begin());
    }

    std::unique_ptr<juce::AudioProcessorEditor> editor_;
    juce::uint32 createdAt_ = juce::Time::getMillisecondCounter(); ///< WS-126
    std::vector<std::string> trace_;                               ///< WS-126
    double scale_ = 1.0;                                           ///< WS-115: escala de contenido aplicada
    std::optional<bool> scaleWorks_; ///< WS-115: resultado de la última escala distinta de 1 que se pidió
    bool scaling_ = false;           ///< dentro de setContentScale(): el cambio de tamaño no es un tamaño natural nuevo
    int naturalWidth_ = 0;           ///< WS-115: tamaño a escala 1
    int naturalHeight_ = 0;
    EditorSize limits_;     ///< WS-115: resizable y límites, sondeados al crear el cuerpo
    bool reverted_ = false; ///< WS-115: aceptó la escala y después volvió a su tamaño natural
};

using GroupMap = std::map<const juce::AudioProcessorParameter*, std::string>;

void collectGroups(const juce::AudioProcessorParameterGroup& group, const std::string& path, GroupMap& out)
{
    for (const auto* node : group)
    {
        if (const auto* parameter = node->getParameter())
        {
            out[parameter] = path;
        }
        else if (const auto* child = node->getGroup())
        {
            const auto name = toStd(child->getName());
            collectGroups(*child, path.empty() ? name : path + "/" + name, out);
        }
    }
}

bool sameInfo(const ParamInfo& a, const ParamInfo& b) noexcept
{
    return a.id == b.id && a.name == b.name && a.unit == b.unit && a.group == b.group &&
           a.defaultValue == b.defaultValue && a.numSteps == b.numSteps && a.flags == b.flags;
}

//======================================================================================================================
/// Modelo de parámetros sobre la lista de JUCE. La lista de punteros de JUCE es fija tras crear la instancia (JUCE no
/// añade ni quita parámetros en caliente; con kParamTitlesChanged sólo cambian los metadatos), así que el hilo de
/// audio puede indexarla sin sincronización. Los metadatos (ParamInfo) son sólo de main.
class JuceParameterModel final : public ParameterModel
{
public:
    explicit JuceParameterModel(juce::AudioPluginInstance& plugin)
        : plugin_(plugin), params_(collectParameters(plugin)), state_(params_.size())
    {
        infos_ = buildInfos();
        rebuildIdIndex();
        for (std::size_t i = 0; i < params_.size(); ++i)
            state_.storeQuietly(i, clampUnit(params_[i]->getValue()));
    }

    // --- ParameterModel --------------------------------------------------------------------------------------------
    std::size_t size() const override
    {
        return params_.size();
    }

    const ParamInfo& info(ParamIndex index) const override
    {
        static const ParamInfo kNone{};
        return index.value < infos_.size() ? infos_[index.value] : kNone;
    }

    std::optional<ParamIndex> find(ParamId id) const override
    {
        const auto it = std::lower_bound(idIndex_.begin(), idIndex_.end(), id.value,
                                         [](const auto& entry, std::uint32_t value) { return entry.first < value; });
        if (it == idIndex_.end() || it->first != id.value)
            return std::nullopt;
        return ParamIndex{it->second};
    }

    float value(ParamIndex index) const noexcept override
    {
        return state_.value(index.value);
    }

    void setValue(ParamIndex index, float normalized, ChangeSource source) override
    {
        if (index.value >= params_.size())
            return;
        const auto& parameterInfo = infos_[index.value];
        if (hasFlag(parameterInfo.flags, ParamFlags::ReadOnly))
            return;
        const float value = quantize(parameterInfo.numSteps, normalized);
        // En main, el host VST3 de JUCE pasa el valor al controlador en el acto (el editor se entera) y lo deja en su
        // caché atómica, que entrega al procesador al principio del siguiente processBlock (SPIKE-ipc, rec. 5).
        // setValue() no llama a los listeners: no hay eco con origen Plugin.
        params_[index.value]->setValue(value);
        state_.publish(index.value, value, source);
    }

    void gesture(ParamIndex index, GesturePhase phase, ChangeSource source) override
    {
        state_.setClientGesture(index.value, phase == GesturePhase::Begin, source);
    }

    std::string valueToText(ParamIndex index, float normalized) const override
    {
        if (index.value >= params_.size())
            return {};
        return toStd(params_[index.value]->getText(clampUnit(normalized), kMaxTextLength));
    }

    std::optional<float> textToValue(ParamIndex index, std::string_view text) const override
    {
        if (index.value >= params_.size() || text.empty())
            return std::nullopt;
        const auto value =
            params_[index.value]->getValueForText(juce::String::fromUTF8(text.data(), static_cast<int>(text.size())));
        if (!std::isfinite(value))
            return std::nullopt;
        return clampUnit(value);
    }

    std::size_t takeUpdates(std::span<ParamUpdate> out) override
    {
        return state_.take(out);
    }

    std::uint32_t layoutRevision() const noexcept override
    {
        return layoutRevision_.load(std::memory_order_acquire);
    }

    // --- Interno ---------------------------------------------------------------------------------------------------
    ParamStateTable& state() noexcept
    {
        return state_;
    }

    /// Recall del bloque (audio): valor al plugin por su caché atómica y a la nuestra con origen Snapshot.
    void applyRecall(std::span<const ParamEvent> events) noexcept
    {
        for (const auto& event : events)
        {
            if (event.index.value >= params_.size())
                continue;
            const float value = clampUnit(event.value);
            params_[event.index.value]->setValue(value);
            state_.publish(event.index.value, value, ChangeSource::Snapshot);
        }
    }

    /// Relee los valores del plugin y publica los que cambiaron (tras setState()). @thread main
    void refreshFromPlugin(ChangeSource source)
    {
        for (std::size_t i = 0; i < params_.size(); ++i)
        {
            const float value = clampUnit(params_[i]->getValue());
            if (value != state_.value(i))
                state_.publish(i, value, source);
        }
    }

    /// Relee los metadatos. true (y layoutRevision() sube) si algo cambió. @thread main
    bool rebuildInfos()
    {
        auto fresh = buildInfos();
        const bool changed = !std::equal(fresh.begin(), fresh.end(), infos_.begin(), infos_.end(), sameInfo);
        if (!changed)
            return false;
        infos_ = std::move(fresh);
        rebuildIdIndex();
        layoutRevision_.fetch_add(1, std::memory_order_acq_rel);
        return true;
    }

private:
    static std::vector<juce::AudioProcessorParameter*> collectParameters(juce::AudioPluginInstance& plugin)
    {
        const auto& list = plugin.getParameters();
        return {list.begin(), list.end()};
    }

    std::vector<ParamInfo> buildInfos() const
    {
        GroupMap groups;
        collectGroups(plugin_.getParameterTree(), {}, groups);
        const auto* bypass = plugin_.getBypassParameter();

        std::vector<ParamInfo> infos;
        infos.reserve(params_.size());
        for (std::size_t i = 0; i < params_.size(); ++i)
        {
            const auto& parameter = *params_[i];
            ParamInfo info;
            const auto* hosted = dynamic_cast<const juce::HostedAudioProcessorParameter*>(&parameter);
            info.id = paramIdFromJuceId(hosted != nullptr ? toStd(hosted->getParameterID()) : std::to_string(i));
            info.name = toStd(parameter.getName(kMaxTextLength));
            info.unit = toStd(parameter.getLabel());
            if (const auto it = groups.find(&parameter); it != groups.end())
                info.group = it->second;
            info.defaultValue = clampUnit(parameter.getDefaultValue());

            const int steps = parameter.getNumSteps();
            if (parameter.isBoolean())
                info.numSteps = 2;
            else if (parameter.isDiscrete() && steps >= 2 &&
                     steps != juce::AudioProcessor::getDefaultNumParameterSteps())
                info.numSteps = steps;

            auto flags = ParamFlags::None;
            if (parameter.isAutomatable())
                flags = flags | ParamFlags::Automatable;
            if (info.numSteps > 0)
                flags = flags | ParamFlags::Discrete;
            if (parameter.isBoolean())
                flags = flags | ParamFlags::Boolean;
            if (isMeterCategory(parameter.getCategory()))
                flags = flags | ParamFlags::ReadOnly;
            if (&parameter == bypass)
                flags = flags | ParamFlags::Bypass;
            info.flags = flags;
            infos.push_back(std::move(info));
        }
        return infos;
    }

    void rebuildIdIndex()
    {
        idIndex_.clear();
        idIndex_.reserve(infos_.size());
        for (std::size_t i = 0; i < infos_.size(); ++i)
            idIndex_.emplace_back(infos_[i].id.value, static_cast<std::uint32_t>(i));
        // Estable: con ids repetidos (colisión de hash en procesadores internos) gana el índice menor.
        std::stable_sort(idIndex_.begin(), idIndex_.end(),
                         [](const auto& a, const auto& b) { return a.first < b.first; });
    }

    juce::AudioPluginInstance& plugin_;
    const std::vector<juce::AudioProcessorParameter*> params_;
    std::vector<ParamInfo> infos_;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> idIndex_; ///< (ParamId, índice) ordenado por id
    ParamStateTable state_;
    std::atomic<std::uint32_t> layoutRevision_{0};
};
} // namespace

//======================================================================================================================
struct JucePluginInstance::Impl final : private juce::AudioProcessorListener, private juce::Timer
{
    Impl(JucePluginInstance& ownerIn, std::unique_ptr<juce::AudioPluginInstance> pluginIn,
         PluginDescription descriptionIn, std::string codecIn)
        : owner(ownerIn), plugin(std::move(pluginIn)), description(std::move(descriptionIn)), codec(std::move(codecIn)),
          model(*plugin)
    {
        tail.store(plugin->getTailLengthSeconds(), std::memory_order_relaxed);
        plugin->addListener(this);
    }

    ~Impl() override
    {
        stopTimer();
        plugin->removeListener(this);
        if (prepared.exchange(false, std::memory_order_acq_rel))
            plugin->releaseResources();
        // Los miembros se destruyen en orden inverso: el modelo (punteros a parámetros) antes que el plugin, cuya
        // destrucción descarga el binario (sólo en main, ADR-0005 §6).
    }

    // --- Audio ----------------------------------------------------------------------------------------------------
    void processChunk(const AudioBlock& io, int offset, int numSamples) noexcept
    {
        const int ioChannels = std::min(io.numChannels, static_cast<int>(channelPointers.size()));
        const bool direct = directIo && ioChannels >= pluginChannels;
        if (direct)
        {
            for (int ch = 0; ch < pluginChannels; ++ch)
                channelPointers[static_cast<std::size_t>(ch)] = io.channels[ch] + offset;
            // Con <= 32 canales AudioBuffer usa su espacio preasignado: no asigna (juce_AudioSampleBuffer.h).
            ioView.setDataToReferTo(channelPointers.data(), pluginChannels, numSamples);
        }
        else
        {
            for (int ch = 0; ch < pluginChannels; ++ch)
            {
                auto* destination = scratch.getWritePointer(ch);
                if (ch < ioChannels)
                    std::memcpy(destination, io.channels[ch] + offset,
                                sizeof(float) * static_cast<std::size_t>(numSamples));
                else
                    std::memset(destination, 0, sizeof(float) * static_cast<std::size_t>(numSamples));
            }
            ioView.setDataToReferTo(scratch.getArrayOfWritePointers(), pluginChannels, numSamples);
        }

        midi.clear(); // clearQuick: conserva la memoria reservada en prepare()
        plugin->processBlock(ioView, midi);
        midi.clear();

        // La salida sólo está en las lanes Main; las de Sidechain son entrada (ProcessSetup).
        if (!direct)
            for (int ch = 0; ch < std::min(ioChannels, mainChannels); ++ch)
                std::memcpy(io.channels[ch] + offset, scratch.getReadPointer(ch),
                            sizeof(float) * static_cast<std::size_t>(numSamples));
    }

    // --- juce::AudioProcessorListener: cualquier hilo (el plugin puede avisar desde su processBlock) -----------------
    void audioProcessorParameterChanged(juce::AudioProcessor*, int index, float newValue) override
    {
        if (index < 0)
            return;
        // Durante setState() en main, los avisos del propio main son de la restauración; los de otros hilos (salidas
        // del procesador en el audio) siguen siendo del plugin.
        const auto source =
            restoringState.load(std::memory_order_acquire) && juce::MessageManager::existsAndIsCurrentThread()
                ? ChangeSource::Session
                : ChangeSource::Plugin;
        model.state().publish(static_cast<std::size_t>(index), clampUnit(newValue), source);
    }

    void audioProcessorChanged(juce::AudioProcessor* processor, const ChangeDetails& details) override
    {
        if (details.latencyChanged && processor != nullptr)
        {
            latency.store(std::max(0, processor->getLatencySamples()), std::memory_order_release);
            latencyDirty.store(true, std::memory_order_release);
        }
        if (details.parameterInfoChanged)
            layoutDirty.store(true, std::memory_order_release);
    }

    void audioProcessorParameterChangeGestureBegin(juce::AudioProcessor*, int index) override
    {
        if (index >= 0)
            model.state().setPluginGesture(static_cast<std::size_t>(index), true);
    }

    void audioProcessorParameterChangeGestureEnd(juce::AudioProcessor*, int index) override
    {
        if (index >= 0)
            model.state().setPluginGesture(static_cast<std::size_t>(index), false);
    }

    // --- juce::Timer (main) ---------------------------------------------------------------------------------------
    void timerCallback() override
    {
        // WS-264 (b): esto corre en el bucle de mensajes de JUCE, fuera de cualquier Engine::pump(), y llama al plugin
        // (getTailLengthSeconds, la lista de parámetros). Con JUCE_CATCH_UNHANDLED_EXCEPTIONS = 0 una excepción que
        // saliera de aquí terminaría el proceso: se contiene y se avisa al listener (AudioHost: `plugin.exception`).
        try
        {
            owner.dispatchPendingEvents();
        }
        catch (const std::exception& error)
        {
            reportTimerException(error.what());
        }
        catch (...)
        {
            reportTimerException("excepción desconocida");
        }
    }

    void reportTimerException(const char* what)
    {
        try
        {
            if (listener != nullptr)
                listener->onPluginException(owner, what);
        }
        catch (...)
        {
        }
    }

    void setTimerRunning(bool running)
    {
        if (running)
            startTimer(kPluginEventPollIntervalMs);
        else
            stopTimer();
    }

    JucePluginInstance& owner;
    std::unique_ptr<juce::AudioPluginInstance> plugin; ///< declarado antes que `model`: se destruye después
    PluginDescription description;
    std::string codec;
    JuceParameterModel model;

    // Audio: todo preasignado en prepare().
    juce::AudioBuffer<float> ioView;  ///< vista sin memoria propia sobre el bloque o sobre `scratch`
    juce::AudioBuffer<float> scratch; ///< sólo si el plugin tiene más canales que el bloque
    juce::MidiBuffer midi;
    std::array<float*, 32> channelPointers{};
    int pluginChannels = 0; ///< canales del buffer de JUCE: max(entradas, salidas, lanes del bloque)
    int mainChannels = 0;   ///< lanes Main del bloque (ProcessSetup::numChannels)
    int maxBlock = 0;
    bool directIo = true;

    std::atomic<bool> prepared{false};
    std::atomic<int> latency{0};
    std::atomic<double> tail{0.0};
    std::atomic<bool> latencyDirty{false};
    std::atomic<bool> layoutDirty{false};
    std::atomic<bool> restoringState{false};

    // Sólo main.
    int lastNotifiedLatency = 0;
    ProcessSetup setup;
    PluginEventListener* listener = nullptr;
    bool hasEditorKnown = false; ///< WS-112: el plugin ya dijo que tiene editor (ver hasEditor())
    std::int64_t lastStateCallMicros = 0;

    static_assert(std::atomic<double>::is_always_lock_free && std::atomic<int>::is_always_lock_free);
};

//======================================================================================================================
JucePluginInstance::JucePluginInstance(std::unique_ptr<juce::AudioPluginInstance> plugin, PluginDescription description,
                                       std::string stateCodec)
    : impl_(std::make_unique<Impl>(*this, std::move(plugin), std::move(description), std::move(stateCodec)))
{
}

JucePluginInstance::~JucePluginInstance() = default;

const PluginDescription& JucePluginInstance::description() const noexcept
{
    return impl_->description;
}

ParameterModel& JucePluginInstance::parameters() noexcept
{
    return impl_->model;
}

bool JucePluginInstance::prepare(const ProcessSetup& setup)
{
    auto& d = *impl_;
    if (setup.numChannels < 1 || setup.numChannels > 2 || setup.sidechainChannels < 0 || setup.sidechainChannels > 2 ||
        setup.maxBlockSize <= 0 || !(setup.sampleRate > 0.0))
        return false;
    if (d.prepared.load(std::memory_order_acquire))
        release();

    auto& plugin = *d.plugin;
    // v1: bus principal con el ancho del canal en entrada y salida; si el setup lo pide, el bus de sidechain (segundo
    // bus de entrada) con su ancho (ADR-0006 §3); el resto de buses, desactivados.
    const auto setOf = [](int channels)
    { return channels == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo(); };
    const auto channelSet = setOf(setup.numChannels);
    const bool withSidechain = setup.sidechainChannels > 0;
    auto layout = plugin.getBusesLayout();
    if (withSidechain && layout.inputBuses.size() < 2)
        return false; // el plugin no declara bus de sidechain
    for (int i = 0; i < layout.inputBuses.size(); ++i)
    {
        auto set = juce::AudioChannelSet::disabled();
        if (i == 0)
            set = channelSet;
        else if (i == 1 && withSidechain)
            set = setOf(setup.sidechainChannels);
        layout.inputBuses.getReference(i) = set;
    }
    for (int i = 0; i < layout.outputBuses.size(); ++i)
        layout.outputBuses.getReference(i) = i == 0 ? channelSet : juce::AudioChannelSet::disabled();
    if (layout != plugin.getBusesLayout() && !plugin.setBusesLayout(layout))
        return false;
    if (plugin.getMainBusNumOutputChannels() != setup.numChannels)
        return false;
    if (!layout.inputBuses.isEmpty() && plugin.getMainBusNumInputChannels() != setup.numChannels)
        return false;
    if (withSidechain && plugin.getChannelCountOfBus(true, 1) != setup.sidechainChannels)
        return false;

    plugin.setProcessingPrecision(juce::AudioProcessor::singlePrecision);
    plugin.setNonRealtime(false);
    plugin.setRateAndBufferSizeDetails(setup.sampleRate, setup.maxBlockSize);
    plugin.prepareToPlay(setup.sampleRate, setup.maxBlockSize);

    // Lanes del AudioBlock: Main y después Sidechain, el mismo orden que el buffer de JUCE (bus 0, bus 1).
    const int blockLanes = setup.numChannels + setup.sidechainChannels;
    d.pluginChannels = std::max({plugin.getTotalNumInputChannels(), plugin.getTotalNumOutputChannels(), blockLanes});
    d.mainChannels = setup.numChannels;
    d.directIo = d.pluginChannels <= blockLanes;
    d.scratch.setSize(d.pluginChannels, setup.maxBlockSize, false, true, false);
    d.midi.ensureSize(kMidiScratchBytes);
    d.maxBlock = setup.maxBlockSize;
    d.setup = setup;
    d.prepared.store(true, std::memory_order_release);

    // Precalentamiento con un bloque de silencio fuera del grafo vivo (SPIKE-juce-host, riesgo 6).
    {
        std::vector<std::vector<float>> silence(static_cast<std::size_t>(blockLanes),
                                                std::vector<float>(static_cast<std::size_t>(setup.maxBlockSize)));
        std::array<float*, 4> pointers{};
        for (std::size_t ch = 0; ch < silence.size(); ++ch)
            pointers[ch] = silence[ch].data();
        AudioBlock warmUp{pointers.data(), blockLanes, setup.maxBlockSize};
        process(warmUp, {});
    }

    // La latencia puede cambiar en prepareToPlay (TDR Nova, SPIKE-juce-host riesgo 5): se lee después. El aviso de
    // JUCE de ese cambio no es "en caliente": no genera evento.
    const int latency = std::max(0, plugin.getLatencySamples());
    d.latency.store(latency, std::memory_order_release);
    d.lastNotifiedLatency = latency;
    d.latencyDirty.store(false, std::memory_order_release);
    d.tail.store(plugin.getTailLengthSeconds(), std::memory_order_release);
    return true;
}

void JucePluginInstance::release()
{
    auto& d = *impl_;
    if (d.prepared.exchange(false, std::memory_order_acq_rel))
        d.plugin->releaseResources();
}

void JucePluginInstance::process(AudioBlock& io, std::span<const ParamEvent> recallEvents) noexcept
{
    auto& d = *impl_;
    // Primero los cambios de setValue() (ya están en la caché de JUCE) y después el recall: al escribirse más tarde en
    // la misma caché, el recall gana si ambos tocan el mismo parámetro.
    d.model.applyRecall(recallEvents);

    if (!d.prepared.load(std::memory_order_acquire) || io.channels == nullptr)
    {
        for (int ch = 0; io.channels != nullptr && ch < io.numChannels; ++ch)
            std::memset(io.channels[ch], 0, sizeof(float) * static_cast<std::size_t>(std::max(0, io.numSamples)));
        return;
    }

    juce::ScopedNoDenormals noDenormals;
    // Un bloque mayor que el preparado se trocea: el plugin nunca recibe más de maxBlockSize muestras.
    for (int offset = 0; offset < io.numSamples;)
    {
        const int count = std::min(d.maxBlock, io.numSamples - offset);
        d.processChunk(io, offset, count);
        offset += count;
    }
}

int JucePluginInstance::latencySamples() const noexcept
{
    return impl_->latency.load(std::memory_order_acquire);
}

std::optional<PluginState> JucePluginInstance::getState()
{
    auto& d = *impl_;
    juce::MemoryBlock block;
    const auto start = std::chrono::steady_clock::now();
    d.plugin->getStateInformation(block);
    d.lastStateCallMicros = microsSince(start);

    PluginState state;
    state.codec = d.codec;
    state.data.resize(block.getSize());
    if (block.getSize() > 0)
        std::memcpy(state.data.data(), block.getData(), block.getSize());
    return state;
}

bool JucePluginInstance::setState(const PluginState& state)
{
    auto& d = *impl_;
    if (state.codec != d.codec || state.data.size() > static_cast<std::size_t>(INT_MAX))
        return false;
    if (!state.data.empty())
    {
        d.restoringState.store(true, std::memory_order_release);
        const auto start = std::chrono::steady_clock::now();
        d.plugin->setStateInformation(state.data.data(), static_cast<int>(state.data.size()));
        d.lastStateCallMicros = microsSince(start);
        d.restoringState.store(false, std::memory_order_release);
    }
    // Algunos plugins no avisan de cada parámetro al restaurar: se relee todo.
    d.model.refreshFromPlugin(ChangeSource::Session);
    return true;
}

bool JucePluginInstance::hasEditor() const
{
    // WS-112: en VST3, JUCE responde creando y destruyendo una vista del editor (tryCreatingView), y el motor lo
    // pregunta al construir el estado en cada publicación (cientos de veces por segundo con param.set continuo): en el
    // soak de 4 h era el 28 % del trabajo de main. Que tiene editor no cambia en la vida de la instancia: el sí se
    // recuerda. El no se vuelve a preguntar (sin vista que crear es barato) por si el plugin aún no podía crearla.
    if (impl_->hasEditorKnown)
        return true;
    impl_->hasEditorKnown = impl_->plugin->hasEditor();
    return impl_->hasEditorKnown;
}

double JucePluginInstance::tailSeconds() const noexcept
{
    return impl_->tail.load(std::memory_order_acquire);
}

void JucePluginInstance::setEventListener(PluginEventListener* listener)
{
    impl_->listener = listener;
    impl_->setTimerRunning(listener != nullptr);
}

void JucePluginInstance::dispatchPendingEvents()
{
    auto& d = *impl_;
    bool refreshTail = false;
    if (d.latencyDirty.exchange(false, std::memory_order_acq_rel))
    {
        refreshTail = true;
        const int latency = d.latency.load(std::memory_order_acquire);
        if (latency != d.lastNotifiedLatency)
        {
            d.lastNotifiedLatency = latency;
            if (d.listener != nullptr)
                d.listener->onPluginLatencyChanged(*this, latency);
        }
    }
    if (d.layoutDirty.exchange(false, std::memory_order_acq_rel))
    {
        refreshTail = true;
        if (d.model.rebuildInfos() && d.listener != nullptr)
            d.listener->onPluginParameterLayoutChanged(*this, d.model.layoutRevision());
    }
    if (refreshTail)
        d.tail.store(d.plugin->getTailLengthSeconds(), std::memory_order_release);
}

bool JucePluginInstance::isPrepared() const noexcept
{
    return impl_->prepared.load(std::memory_order_acquire);
}

ProcessSetup JucePluginInstance::currentSetup() const
{
    return impl_->setup;
}

std::int64_t JucePluginInstance::lastStateCallMicros() const noexcept
{
    return impl_->lastStateCallMicros;
}

juce::AudioPluginInstance& JucePluginInstance::juceProcessor() noexcept
{
    return *impl_->plugin;
}

std::unique_ptr<EditorSurface> JucePluginInstance::createEditorSurface(const EditorSurfaceOptions& options,
                                                                       EditorSurfaceClient& client, std::string& error)
{
    auto& plugin = *impl_->plugin;
    if (!plugin.hasEditor())
    {
        error = "el plugin no tiene editor";
        return nullptr;
    }
    std::unique_ptr<juce::AudioProcessorEditor> editor(plugin.createEditorAndMakeActive());
    if (editor == nullptr)
    {
        error = "createEditorAndMakeActive() no devolvió editor";
        return nullptr;
    }
    return createWindowedEditorSurface(std::make_unique<JuceEditorBody>(std::move(editor)), options, client, error);
}

std::optional<EditorSize> JucePluginInstance::measureEditor(EditorMeasureStats& stats)
{
    stats = {};
    auto& plugin = *impl_->plugin;
    if (plugin.getActiveEditor() != nullptr)
    {
        stats.error = "el editor está abierto"; // nunca un segundo editor: algunos plugins se caen (JUCE, VST3)
        return std::nullopt;
    }
    if (!hasEditor())
    {
        stats.error = "el plugin no tiene editor";
        return std::nullopt;
    }
    auto start = std::chrono::steady_clock::now();
    std::unique_ptr<juce::AudioProcessorEditor> editor(plugin.createEditorAndMakeActive());
    stats.createMs = static_cast<double>(microsSince(start)) / 1000.0;
    if (editor == nullptr)
    {
        stats.error = "createEditorAndMakeActive() no devolvió editor";
        return std::nullopt;
    }
    // Sin ventana: VST3 crea la vista y lee getSize/canResize, pero no la incrusta (attached) hasta mostrarse.
    start = std::chrono::steady_clock::now();
    EditorSize size;
    const auto natural = visibleSizeOf(*editor);
    size.width = natural.x;
    size.height = natural.y;
    size.resizable = editor->isResizable();
    if (size.resizable)
        probeLimits(*editor, size);
    else
    {
        size.minWidth = size.maxWidth = size.width;
        size.minHeight = size.maxHeight = size.height;
    }
    // Escala de contenido: a la mitad y vuelta a 1 (que el plugin no guarde la de la prueba).
    editor->setScaleFactor(0.5f);
    const auto half = visibleSizeOf(*editor);
    size.scalable = half.x < natural.x || half.y < natural.y;
    editor->setScaleFactor(1.0f);
    stats.probeMs = static_cast<double>(microsSince(start)) / 1000.0;
    start = std::chrono::steady_clock::now();
    plugin.editorBeingDeleted(editor.get());
    editor.reset();
    stats.destroyMs = static_cast<double>(microsSince(start)) / 1000.0;
    if (size.width <= 0 || size.height <= 0)
    {
        stats.error = "el editor no dio tamaño";
        return std::nullopt;
    }
    return size;
}

//======================================================================================================================
std::unique_ptr<JucePluginInstance> wrapJucePlugin(std::unique_ptr<juce::AudioPluginInstance> plugin,
                                                   PluginDescription description, std::string stateCodec)
{
    if (plugin == nullptr)
        return nullptr;
    return std::unique_ptr<JucePluginInstance>(
        new JucePluginInstance(std::move(plugin), std::move(description), std::move(stateCodec)));
}

JucePluginInstance* asJucePluginInstance(PluginInstance* instance) noexcept
{
    return dynamic_cast<JucePluginInstance*>(instance);
}

int declaredSidechainChannels(const juce::AudioPluginInstance& plugin)
{
    // VST3: los buses auxiliares de entrada llegan a JUCE como buses 1..n con su disposición de altavoces como layout
    // por defecto, aunque estén inactivos (kDefaultActive) hasta que el host los activa.
    if (plugin.getBusCount(true) < 2)
        return 0;
    const auto* bus = plugin.getBus(true, 1);
    if (bus == nullptr)
        return 0;
    return std::clamp(bus->getDefaultLayout().size(), 0, 2);
}

ParamId paramIdFromJuceId(std::string_view juceParameterId) noexcept
{
    std::uint32_t number = 0;
    const auto* first = juceParameterId.data();
    const auto* last = first + juceParameterId.size();
    const auto [end, error] = std::from_chars(first, last, number);
    if (!juceParameterId.empty() && error == std::errc{} && end == last)
        return ParamId{number};
    const auto hash = juce::String::fromUTF8(first, static_cast<int>(juceParameterId.size())).hashCode();
    return ParamId{static_cast<std::uint32_t>(hash) & 0x7FFF'FFFFu};
}
} // namespace backlinedsp::plugins_detail
