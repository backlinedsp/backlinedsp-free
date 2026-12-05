// GUI de CLAP (WS-014 b): ver ClapEditorSurface.h.

#include "plugins/clap/ClapEditorSurface.h"

#include "plugins/EditorWindow.h"
#include "plugins/clap/ClapPluginInstance.h"

#include <clap/clap.h>

#include <juce_gui_extra/juce_gui_extra.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <optional>
#include <utility>

namespace backlinedsp::plugins_detail
{
namespace
{
/// WS-115: lado con el que se sondea el tamaño máximo de una GUI redimensionable (adjust_size); si el plugin no lo
/// reduce, no tiene máximo.
constexpr std::uint32_t kClapProbeHuge = 16384;

/// WS-115: límites de una GUI redimensionable con adjust_size (no cambia el tamaño, gui.h), en píxeles lógicos.
void probeClapLimits(const clap_plugin_t* plugin, const clap_plugin_gui_t& gui, double scale, bool physical,
                     EditorSize& size)
{
    size.minWidth = 1;
    size.minHeight = 1;
    size.maxWidth = 0;
    size.maxHeight = 0;
    if (gui.adjust_size == nullptr)
        return;
    std::uint32_t width = 1;
    std::uint32_t height = 1;
    if (gui.adjust_size(plugin, &width, &height) && width > 0 && height > 0)
    {
        size.minWidth = clapToLogical(width, scale, physical);
        size.minHeight = clapToLogical(height, scale, physical);
    }
    width = kClapProbeHuge;
    height = kClapProbeHuge;
    if (gui.adjust_size(plugin, &width, &height) && width > 0 && height > 0)
    {
        size.maxWidth = width < kClapProbeHuge ? clapToLogical(width, scale, physical) : 0;
        size.maxHeight = height < kClapProbeHuge ? clapToLogical(height, scale, physical) : 0;
    }
}

#if JUCE_WINDOWS || JUCE_MAC
/// Ventana nativa propia, hija de la ventana del motor y bajo la barra, donde el plugin incrusta su vista (set_parent).
/// Es la ventana de un componente JUCE propio reparentada por HWNDComponent (Windows) o NSViewComponent (macOS): el
/// mismo patrón que el host VST3 de JUCE (VST3PluginWindow::ViewComponent). La pinta de negro hasta que el plugin
/// pinta encima.
#if JUCE_WINDOWS
using NativeParentBase = juce::HWNDComponent;
#else
using NativeParentBase = juce::NSViewComponent;
#endif

class NativeParent final : public NativeParentBase
{
public:
    NativeParent()
    {
        setOpaque(true);
        inner_.addToDesktop(0); // oculta: sólo da la ventana nativa
        if (auto* peer = inner_.getPeer())
        {
#if JUCE_WINDOWS
            setHWND(peer->getNativeHandle());
#else
            setView(peer->getNativeHandle()); // macOS: sin probar (sin máquina)
#endif
        }
    }

    ~NativeParent() override
    {
#if JUCE_MAC
        setView(nullptr);
#endif
    }

    void* handle() const
    {
#if JUCE_WINDOWS
        return getHWND();
#else
        return getView();
#endif
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colours::black);
    }

private:
    struct Inner final : public juce::Component
    {
        Inner()
        {
            setOpaque(true);
        }

        void paint(juce::Graphics& g) override
        {
            g.fillAll(juce::Colours::black);
        }
    };

    Inner inner_; ///< se destruye antes que la base: JUCE destruye su ventana y la base sólo la suelta
};
#endif

//======================================================================================================================
class ClapEditorBody final : public EditorBody, private ClapGuiClient
{
public:
    ClapEditorBody(ClapPluginInstance& instance, const clap_plugin_gui_t& gui, ClapGuiChoice choice, std::string title,
                   double scale)
        : instance_(&instance), gui_(gui), choice_(std::move(choice)), title_(std::move(title)),
          scale_(scale > 0.0 ? scale : 1.0)
    {
    }

    ~ClapEditorBody() override
    {
        scaleNotifier_.reset();
        destroyGui(); // antes de destruir la ventana donde está incrustada la vista del plugin
        parent_.reset();
    }

    ClapEditorBody(const ClapEditorBody&) = delete;
    ClapEditorBody& operator=(const ClapEditorBody&) = delete;

    /// create + (incrustada) set_scale, can_resize, get_resize_hints, get_size. false y `error` si falla.
    bool create(std::string& error)
    {
        const auto* p = plugin();
        if (gui_.create == nullptr || !gui_.create(p, choice_.api, choice_.floating))
        {
            error = "clap.gui create() devolvió false";
            return false;
        }
        created_ = true;
        instance_->setGuiClient(this);
        if (choice_.floating)
        {
            setSize(0, 0); // la ventana del motor lleva sólo la barra
            return true;
        }
        if (physicalPixels() && gui_.set_scale != nullptr)
            scaleApplied_ = gui_.set_scale(p, scale_);
        resizable_ = gui_.can_resize != nullptr && gui_.can_resize(p);
        readHints();
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        if (gui_.get_size == nullptr || !gui_.get_size(p, &width, &height) || width == 0 || height == 0)
        {
            error = "clap.gui get_size() falló";
            return false;
        }
        applySize(width, height);
        naturalApiWidth_ = width; // WS-115: tamaño natural (también el de una GUI redimensionable)
        naturalApiHeight_ = height;
        limits_.resizable = resizable_; // WS-115: una vez (adjust_size llama al plugin)
        if (resizable_)
            probeClapLimits(p, gui_, scale_, physicalPixels(), limits_);
        return true;
    }

    bool attach(juce::Component& window, std::string& error) override
    {
        const auto* p = plugin();
        clap_window_t native{};
        native.api = choice_.api;
        if (choice_.floating)
        {
            native.ptr = window.getWindowHandle();
            if (gui_.set_transient != nullptr)
                gui_.set_transient(p, &native); // sin éxito no es fatal: la ventana flotante queda suelta
            if (gui_.suggest_title != nullptr)
                gui_.suggest_title(p, title_.c_str());
            return true;
        }
#if JUCE_WINDOWS || JUCE_MAC
        parent_ = std::make_unique<NativeParent>();
        parent_->setBounds(getLocalBounds());
        addAndMakeVisible(*parent_); // HWNDComponent la reparenta como hija (oculta) de la ventana del motor
        native.ptr = parent_->handle();
#endif
        if (native.ptr == nullptr)
        {
            error = "sin ventana nativa para la vista del plugin";
            return false;
        }
        if (gui_.set_parent == nullptr || !gui_.set_parent(p, &native))
        {
            error = "clap.gui set_parent() devolvió false";
            return false;
        }
#if JUCE_WINDOWS
        parent_->updateHWNDBounds();
#endif
        // Escala real de la ventana ya en el escritorio, y sus cambios si pasa a otra pantalla.
        scaleNotifier_ =
            std::make_unique<juce::NativeScaleFactorNotifier>(this, [this](float scale) { onScaleChanged(scale); });
        return true;
    }

    void shown() override
    {
        if (alive() && gui_.show != nullptr)
            gui_.show(plugin());
    }

    void hiding() override
    {
        if (alive() && gui_.hide != nullptr)
            gui_.hide(plugin());
    }

    void resized() override
    {
        if (parent_ != nullptr)
            parent_->setBounds(getLocalBounds());
    }

    EditorResizeResult resizeContent(int width, int height) override
    {
        const EditorResizeResult unchanged{false, getWidth(), getHeight()};
        if (!alive() || choice_.floating || !resizable_ || gui_.set_size == nullptr || width <= 0 || height <= 0)
            return unchanged;
        const auto* p = plugin();
        auto apiWidth = clapFromLogical(width, scale_, physicalPixels());
        auto apiHeight = clapFromLogical(height, scale_, physicalPixels());
        if (gui_.adjust_size != nullptr && !gui_.adjust_size(p, &apiWidth, &apiHeight))
            return unchanged;
        if (apiWidth == 0 || apiHeight == 0 || !fits(apiWidth, apiHeight) || !gui_.set_size(p, apiWidth, apiHeight))
            return unchanged;
        applySize(apiWidth, apiHeight);
        return {true, getWidth(), getHeight()};
    }

    EditorSurfaceInfo info() const override
    {
        EditorSurfaceInfo info;
        info.api = choice_.api != nullptr ? choice_.api : "";
        info.preferredApi = choice_.preferredApi;
        info.preferredFloating = choice_.preferredFloating;
        info.floating = choice_.floating;
        info.resizable = resizable_ && !choice_.floating;
        info.scale = scale_;
        info.contentWidth = getWidth();
        info.contentHeight = getHeight();
        info.contentScale = contentScale_;
        return info;
    }

    /// WS-115: escala de contenido con gui.set_scale (sólo win32, que trabaja en píxeles físicos: escala de la
    /// pantalla x escala de contenido) y get_size. En cocoa no hay escala de contenido (píxeles lógicos).
    bool setContentScale(double scale) override
    {
        if (!alive() || choice_.floating)
            return false;
        if (!physicalPixels() || gui_.set_scale == nullptr)
        {
            if (scale != 1.0)
                scaleWorks_ = false;
            return false;
        }
        const auto* p = plugin();
        const int beforeWidth = getWidth();
        const int beforeHeight = getHeight();
        const bool accepted = gui_.set_scale(p, scale_ * scale);
        std::uint32_t width = apiWidth_;
        std::uint32_t height = apiHeight_;
        if (accepted && gui_.get_size != nullptr && gui_.get_size(p, &width, &height) && width > 0 && height > 0)
        {
            scaling_ = true;
            applySize(width, height);
            scaling_ = false;
        }
        const bool changed = scaleChangedSize(beforeWidth, beforeHeight, getWidth(), getHeight());
        if (scale != 1.0)
            scaleWorks_ = changed;
        if (changed || scale == 1.0)
            contentScale_ = scale;
        else if (accepted)
            gui_.set_scale(p, scale_ * contentScale_); // la ignora: que no se quede con la pedida
        return changed;
    }

    double contentScale() const override
    {
        return contentScale_;
    }

    bool scaleReverted() const override
    {
        return reverted_;
    }

    EditorSizeReport editorSize() const override
    {
        EditorSizeReport report;
        if (choice_.floating || naturalApiWidth_ == 0 || naturalApiHeight_ == 0)
            return report; // GUI flotante: el host no la dimensiona (tamaño 0 = desconocido)
        report.size = limits_;
        report.size.width = clapToLogical(naturalApiWidth_, scale_, physicalPixels());
        report.size.height = clapToLogical(naturalApiHeight_, scale_, physicalPixels());
        if (!report.size.resizable)
        {
            report.size.minWidth = report.size.maxWidth = report.size.width;
            report.size.minHeight = report.size.maxHeight = report.size.height;
        }
        report.size.scalable = scaleWorks_.value_or(false);
        report.scalableKnown = scaleWorks_.has_value();
        return report;
    }

    void* pluginParentHandle() const override
    {
#if JUCE_WINDOWS || JUCE_MAC
        return parent_ != nullptr ? parent_->handle() : nullptr;
#else
        return nullptr;
#endif
    }

private:
    // --- ClapGuiClient (main) -----------------------------------------------------------------------------------
    bool onGuiRequestResize(std::uint32_t width, std::uint32_t height) override
    {
        if (!alive() || choice_.floating || !fits(width, height))
            return false;
        applySize(width, height); // el plugin redimensiona su vista; el host, la ventana (gui.h: sin set_size)
        return true;
    }

    void onGuiDeferredResize(std::uint32_t width, std::uint32_t height) override
    {
        if (!onGuiRequestResize(width, height) && alive() && !choice_.floating && gui_.set_size != nullptr)
            gui_.set_size(plugin(), apiWidth_, apiHeight_); // gui.h: deshacer con set_size
    }

    void onGuiRequestShow() override
    {
        post(EditorSurfaceRequest::Show);
    }

    void onGuiRequestHide() override
    {
        post(EditorSurfaceRequest::Hide);
    }

    void onGuiClosed(bool wasDestroyed) override
    {
        if (wasDestroyed)
        {
            pluginDestroyedGui_ = true; // ya no se llama a show/hide; destroy sí, para confirmarlo (gui.h)
            post(EditorSurfaceRequest::Close);
        }
        else
        {
            post(EditorSurfaceRequest::Hide);
        }
    }

    void onGuiResizeHintsChanged() override
    {
        if (alive())
            readHints();
    }

    void onGuiInstanceDestroyed() override
    {
        destroyGui();
        instanceGone_ = true;
    }

    // --- Utilidades ---------------------------------------------------------------------------------------------
    const clap_plugin_t* plugin() const noexcept
    {
        return instance_->clapPlugin();
    }

    bool alive() const noexcept
    {
        return created_ && !instanceGone_ && !pluginDestroyedGui_;
    }

    bool physicalPixels() const noexcept
    {
        return choice_.api != nullptr && std::strcmp(choice_.api, CLAP_WINDOW_API_WIN32) == 0;
    }

    void destroyGui()
    {
        if (!created_ || instanceGone_)
            return;
        created_ = false;
        instance_->setGuiClient(nullptr);
        if (gui_.destroy != nullptr)
            gui_.destroy(plugin());
    }

    void readHints()
    {
        hints_ = {};
        hasHints_ = gui_.get_resize_hints != nullptr && gui_.get_resize_hints(plugin(), &hints_);
    }

    void applySize(std::uint32_t width, std::uint32_t height)
    {
        apiWidth_ = width;
        apiHeight_ = height;
        // WS-115: una GUI fija que cambia de tamaño por su cuenta: a escala 1, tamaño natural nuevo; con escala, si
        // vuelve al natural es que la deshizo (se da por ignorada). La de una redimensionable es la inicial.
        if (!scaling_ && !resizable_ && naturalApiWidth_ > 0)
        {
            if (contentScale_ == 1.0)
            {
                naturalApiWidth_ = width;
                naturalApiHeight_ = height;
            }
            else if (const double ratio = static_cast<double>(width) / naturalApiWidth_; std::abs(ratio - 1.0) < 0.02)
            {
                contentScale_ = 1.0;
                scaleWorks_ = false;
                reverted_ = true;
                // Que el plugin vuelva a tener la escala de la pantalla (en un mensaje posterior: esto llega dentro de
                // su petición de tamaño).
                juce::MessageManager::callAsync(
                    [safe = juce::Component::SafePointer<ClapEditorBody>(this)]
                    {
                        if (auto* body = safe.getComponent();
                            body != nullptr && body->alive() && body->gui_.set_scale != nullptr)
                            body->gui_.set_scale(body->plugin(), body->scale_);
                    });
            }
            else
                contentScale_ = std::round(ratio * 100.0) / 100.0;
        }
        setSize(clapToLogical(width, scale_, physicalPixels()), clapToLogical(height, scale_, physicalPixels()));
    }

    /// ¿Cabe el editor (más la barra y el marco de la ventana) en el área útil de la pantalla de la ventana?
    bool fits(std::uint32_t width, std::uint32_t height) const
    {
        const int logicalWidth = clapToLogical(width, scale_, physicalPixels());
        const int logicalHeight = clapToLogical(height, scale_, physicalPixels());
        const auto* top = getTopLevelComponent();
        const auto& displays = juce::Desktop::getInstance().getDisplays();
        const auto* display = displays.getDisplayForRect(top != nullptr ? top->getScreenBounds() : getScreenBounds());
        if (display == nullptr)
            return false;
        int frameWidth = 0;
        int frameHeight = 0;
        if (auto* peer = top != nullptr ? top->getPeer() : nullptr)
        {
            const auto frame = peer->getFrameSize();
            frameWidth = frame.getLeftAndRight();
            frameHeight = frame.getTopAndBottom();
        }
        const auto area = display->userBounds;
        return static_cast<float>(logicalWidth + frameWidth) <= area.getWidth() &&
               static_cast<float>(logicalHeight + kEditorHostBarHeight + frameHeight) <= area.getHeight();
    }

    void onScaleChanged(float scale)
    {
        if (!alive() || choice_.floating || !physicalPixels() || !(scale > 0.0f) ||
            std::abs(static_cast<double>(scale) - scale_) < 1e-3)
            return;
        scale_ = scale;
        if (gui_.set_scale != nullptr)
            scaleApplied_ = gui_.set_scale(plugin(), scale_ * contentScale_); // WS-115: con la de contenido
        std::uint32_t width = apiWidth_;
        std::uint32_t height = apiHeight_;
        if (gui_.get_size != nullptr && gui_.get_size(plugin(), &width, &height) && width > 0 && height > 0)
            applySize(width, height);
        else
            applySize(apiWidth_, apiHeight_);
    }

    /// Avisa al host en un mensaje posterior de main: nunca dentro de la llamada del plugin ni de la instancia.
    void post(EditorSurfaceRequest request)
    {
        juce::MessageManager::callAsync(
            [safe = juce::Component::SafePointer<ClapEditorBody>(this), request]
            {
                if (auto* body = safe.getComponent(); body != nullptr && body->onRequest)
                    body->onRequest(request);
            });
    }

    ClapPluginInstance* instance_;
    const clap_plugin_gui_t& gui_; ///< del binario del plugin: válida mientras viva la instancia
    ClapGuiChoice choice_;
    std::string title_;
    double scale_ = 1.0;
    bool scaleApplied_ = false;
    bool resizable_ = false;
    bool created_ = false;
    bool instanceGone_ = false;
    bool pluginDestroyedGui_ = false;
    std::uint32_t apiWidth_ = 0; ///< tamaño actual en píxeles de la API
    std::uint32_t apiHeight_ = 0;
    // --- WS-115 ---
    std::uint32_t naturalApiWidth_ = 0; ///< tamaño a escala de contenido 1, en píxeles de la API
    std::uint32_t naturalApiHeight_ = 0;
    double contentScale_ = 1.0;
    std::optional<bool> scaleWorks_; ///< resultado de la última escala distinta de 1 que se pidió
    bool scaling_ = false;           ///< dentro de setContentScale()
    bool reverted_ = false;          ///< aceptó la escala y volvió a su tamaño natural
    EditorSize limits_;              ///< resizable y límites, sondeados al crear
    clap_gui_resize_hints_t hints_{};
    bool hasHints_ = false;
#if JUCE_WINDOWS || JUCE_MAC
    std::unique_ptr<NativeParent> parent_;
#else
    std::unique_ptr<juce::Component> parent_;
#endif
    std::unique_ptr<juce::NativeScaleFactorNotifier> scaleNotifier_;
};

std::string boundedText(const char* text, std::size_t capacity)
{
    if (text == nullptr)
        return {};
    std::size_t length = 0;
    while (length < capacity && text[length] != '\0')
        ++length;
    return {text, length};
}
} // namespace

const char* clapPlatformWindowApi() noexcept
{
#if defined(_WIN32)
    return CLAP_WINDOW_API_WIN32;
#elif defined(__APPLE__)
    return CLAP_WINDOW_API_COCOA;
#else
    return nullptr; // X11/Wayland: fuera de alcance (timer-support, posix-fd-support)
#endif
}

ClapGuiChoice negotiateClapGui(const clap_plugin* plugin, const clap_plugin_gui* gui)
{
    ClapGuiChoice choice;
    const char* api = clapPlatformWindowApi();
    if (plugin == nullptr || gui == nullptr || api == nullptr || gui->is_api_supported == nullptr ||
        gui->create == nullptr || gui->destroy == nullptr || gui->show == nullptr)
        return choice;
    if (gui->get_preferred_api != nullptr)
    {
        const char* preferred = nullptr;
        bool preferredFloating = false;
        if (gui->get_preferred_api(plugin, &preferred, &preferredFloating) && preferred != nullptr)
        {
            choice.preferredApi = boundedText(preferred, 64);
            choice.preferredFloating = preferredFloating;
        }
    }
    if (gui->is_api_supported(plugin, api, false) && gui->set_parent != nullptr && gui->get_size != nullptr)
    {
        choice.supported = true;
        choice.api = api;
        choice.floating = false;
    }
    else if (gui->is_api_supported(plugin, api, true))
    {
        choice.supported = true;
        choice.api = api;
        choice.floating = true;
    }
    return choice;
}

int clapToLogical(std::uint32_t pixels, double scale, bool physicalPixels) noexcept
{
    if (!physicalPixels || !(scale > 0.0))
        return std::max(1, static_cast<int>(std::min<std::uint32_t>(pixels, 1u << 24)));
    return std::max(1, static_cast<int>(std::lround(static_cast<double>(pixels) / scale)));
}

std::uint32_t clapFromLogical(int pixels, double scale, bool physicalPixels) noexcept
{
    const int clamped = std::clamp(pixels, 1, 1 << 24);
    if (!physicalPixels || !(scale > 0.0))
        return static_cast<std::uint32_t>(clamped);
    return static_cast<std::uint32_t>(std::max(1L, std::lround(static_cast<double>(clamped) * scale)));
}

std::optional<EditorSize> measureClapEditor(ClapPluginInstance& instance, EditorMeasureStats& stats)
{
    using clock = std::chrono::steady_clock;
    const auto msSince = [](clock::time_point start)
    { return std::chrono::duration<double, std::milli>(clock::now() - start).count(); };
    stats = {};
    if (instance.guiClient() != nullptr)
    {
        stats.error = "la GUI del plugin está abierta"; // nunca una segunda GUI
        return std::nullopt;
    }
    const auto* gui = instance.guiExtension();
    if (gui == nullptr)
    {
        stats.error = "el plugin no ofrece clap.gui";
        return std::nullopt;
    }
    const auto choice = negotiateClapGui(instance.clapPlugin(), gui);
    if (!choice.supported || choice.floating)
    {
        stats.error = choice.floating ? "GUI flotante: el host no la dimensiona" : "sin GUI con la API nativa";
        return std::nullopt;
    }
    const auto* p = instance.clapPlugin();
    auto start = clock::now();
    if (!gui->create(p, choice.api, false))
    {
        stats.createMs = msSince(start);
        stats.error = "clap.gui create() devolvió false";
        return std::nullopt;
    }
    stats.createMs = msSince(start);
    start = clock::now();
    // Sin ventana (sin set_parent): a escala 1, un píxel de la API es uno lógico.
    const bool physical = std::strcmp(choice.api, CLAP_WINDOW_API_WIN32) == 0;
    const bool canScale = physical && gui->set_scale != nullptr;
    if (canScale)
        gui->set_scale(p, 1.0);
    EditorSize size;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    const bool sized = gui->get_size != nullptr && gui->get_size(p, &width, &height) && width > 0 && height > 0;
    if (sized)
    {
        size.width = clapToLogical(width, 1.0, physical);
        size.height = clapToLogical(height, 1.0, physical);
        size.resizable = gui->can_resize != nullptr && gui->can_resize(p);
        if (size.resizable)
            probeClapLimits(p, *gui, 1.0, physical, size);
        else
        {
            size.minWidth = size.maxWidth = size.width;
            size.minHeight = size.maxHeight = size.height;
        }
        if (canScale && gui->set_scale(p, 0.5))
        {
            std::uint32_t halfWidth = width;
            std::uint32_t halfHeight = height;
            size.scalable = gui->get_size(p, &halfWidth, &halfHeight) && (halfWidth < width || halfHeight < height);
            gui->set_scale(p, 1.0);
        }
    }
    stats.probeMs = msSince(start);
    start = clock::now();
    gui->destroy(p);
    stats.destroyMs = msSince(start);
    if (!sized)
    {
        stats.error = "clap.gui get_size() falló";
        return std::nullopt;
    }
    return size;
}

std::unique_ptr<EditorSurface> createClapEditorSurface(ClapPluginInstance& instance,
                                                       const EditorSurfaceOptions& options, EditorSurfaceClient& client,
                                                       std::string& error)
{
    const auto* gui = instance.guiExtension();
    if (gui == nullptr)
    {
        error = "el plugin no ofrece clap.gui";
        return nullptr;
    }
    auto choice = negotiateClapGui(instance.clapPlugin(), gui);
    if (!choice.supported)
    {
        error = "el plugin no admite la ventana nativa de este sistema";
        return nullptr;
    }
    double scale = 1.0;
    if (const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForPoint(
            juce::Point<float>{static_cast<float>(options.x), static_cast<float>(options.y)}))
        scale = display->scale; // provisional: al quedar en el escritorio se usa la escala real de la ventana
    auto body = std::make_unique<ClapEditorBody>(instance, *gui, std::move(choice), options.title, scale);
    if (!body->create(error))
        return nullptr; // ~ClapEditorBody llama a destroy si create llegó a funcionar
    return createWindowedEditorSurface(std::move(body), options, client, error);
}
} // namespace backlinedsp::plugins_detail
