// WS-183: al cerrar u ocultar la ventana de un editor que tiene el primer plano, el host lo cede ANTES de destruirla u
// ocultarla: a la otra flotante visible más alta del orden Z o, si era la última, a la ventana principal de BacklineDSP
// (la dueña, WS-123); nunca a otra aplicación (feedback de la beta.9: al cerrar la última flotante con la X o con
// «Cerrar» quedaba delante una carpeta del Explorador). En editor.hide (el ocultado por tapar PÁNICO, WS-179), a la
// principal. Ronda 2 (QA): en Anterior/Siguiente, al editor siguiente y nunca a la principal (H1); sin dueña conocida,
// de flotante a flotante y, si era la última, nada (H2); los casos que tocan el entorno lo restauran con RAII (H3); una
// cesión no confirmada se anota sin reintentar (H5). Análisis: WS-183.
//
// - [ws183][logic]: la decisión pura (decideForegroundHandoff) y lo que se observa del sistema
//   (observeForegroundHandoff) con un doble del sistema de ventanas. Sin ventanas.
// - [ws183][host]: JucePluginEditorHost real con dobles de la instancia, de la superficie y del sistema de ventanas
//   (ForegroundSystem): el orden «ceder el primer plano -> destruir u ocultar» en cada vía (editor.close, la X y
//   «Cerrar» de la barra de host por onSurfaceAction(Close), la petición del plugin, closeAll, editor.hide, la
//   recreación por escala, la navegación con hideForNavigation), dos flotantes (queda la otra; al cerrar la segunda,
//   la principal), flotantes sin dueña, y los «no tocar» (primer plano ajeno o ya en la app, dueña minimizada u oculta,
//   cesión apagada, cesión rechazada o no confirmada). Sin ventanas: los handles son números falsos que sólo ve el
//   doble. Necesita el MessageManager (ScopedJuceRuntime) para los mensajes posteriores de main (postAction).
// - [.][ws183-demo] (oculto): el mismo host con los dobles, escenario por escenario, imprime los eventos y dónde queda
//   el primer plano. Sin ventanas.
// - [.][ws183-real] (oculto; NO se ejecuta en las suites): el probe con ventanas reales en dos procesos (el motor como
//   proceso hijo, la app y una «carpeta» de prueba en este), en la pantalla virtual del host de editores. Toma el
//   primer plano a propósito (menos de 2 s por caso) y lo devuelve a la ventana inicial. Compara el comportamiento
//   anterior (BACKLINEDSP_NO_FOREGROUND_HANDOFF=1 en el hijo) con el nuevo. Se ejecuta a mano con el equipo libre:
//   el comando y su lectura están en el informe de la tarea WS-183.
//
// Nunca entrada simulada (ni SendInput ni clics): la X se ejercita con WM_SYSCOMMAND/SC_CLOSE publicado a nuestra
// propia ventana, que es el camino del botón del marco. Nombres de TEST_CASE en ASCII.

#include "../graph/FakePlugin.h" // NullParameterModel
#include "audio/JuceRuntime.h"
#include "plugins/JucePluginEditorHost.h"
#include "protocol/Env.h"

#if defined(_WIN32)
#include "Ws123Support.h"
#endif

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::plugins_detail;
using backlinedsp::audio_detail::ScopedJuceRuntime;

namespace
{
using Log = std::vector<std::string>;

void* fakeHandle(std::uintptr_t value)
{
    return reinterpret_cast<void*>(value);
}

std::uint64_t numberOf(void* handle)
{
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(handle));
}

/// Doble del sistema de ventanas: ventanas con nombre, dueña, visibilidad, habilitación y minimizado; orden Z (la
/// primera, la más alta) y primer plano. setForeground anota «foreground <nombre>» en el registro compartido y, si lo
/// acepta, sube la ventana al frente y le da el primer plano (como Windows).
class FakeWindows final : public ForegroundSystem
{
public:
    struct Window
    {
        std::string name;
        void* owner = nullptr;
        bool visible = true;
        bool enabled = true;
        bool minimised = false;
    };

    explicit FakeWindows(std::shared_ptr<Log> log) : log_(std::move(log))
    {
    }

    /// Ventana nueva, encima de todas.
    void add(void* handle, std::string name, void* owner = nullptr, bool visible = true)
    {
        windows_[handle] = Window{std::move(name), owner, visible, true, false};
        zOrder_.erase(std::remove(zOrder_.begin(), zOrder_.end(), handle), zOrder_.end());
        zOrder_.insert(zOrder_.begin(), handle);
    }

    /// La ventana desaparece (destruida): sin primer plano si lo tenía (el doble no imita la elección de Windows).
    void remove(void* handle)
    {
        windows_.erase(handle);
        zOrder_.erase(std::remove(zOrder_.begin(), zOrder_.end(), handle), zOrder_.end());
        if (foreground_ == handle)
            foreground_ = nullptr;
    }

    Window& at(void* handle)
    {
        return windows_.at(handle);
    }

    /// Lo que hace un clic del usuario: primer plano y al frente.
    void activate(void* handle)
    {
        foreground_ = handle;
        raise(handle);
    }

    void raise(void* handle)
    {
        zOrder_.erase(std::remove(zOrder_.begin(), zOrder_.end(), handle), zOrder_.end());
        zOrder_.insert(zOrder_.begin(), handle);
    }

    void* foreground() const noexcept
    {
        return foreground_;
    }

    std::string nameOf(void* handle) const
    {
        const auto it = windows_.find(handle);
        return it == windows_.end() ? std::string("?") : it->second.name;
    }

    bool accept = true; ///< false: el sistema rechaza setForeground
    /// false: el sistema acepta la petición pero el primer plano no cambia (activación pendiente en otro hilo, QA H5)
    bool switchOnAccept = true;

    void* foregroundWindow() const override
    {
        return foreground_;
    }

    void* ownerOf(void* window) const override
    {
        const auto it = windows_.find(window);
        return it == windows_.end() ? nullptr : it->second.owner;
    }

    bool isVisible(void* window) const override
    {
        const auto it = windows_.find(window);
        return it != windows_.end() && it->second.visible;
    }

    bool isEnabled(void* window) const override
    {
        const auto it = windows_.find(window);
        return it != windows_.end() && it->second.enabled;
    }

    bool isMinimised(void* window) const override
    {
        const auto it = windows_.find(window);
        return it != windows_.end() && it->second.minimised;
    }

    int zIndex(void* window) const override
    {
        const auto it = std::find(zOrder_.begin(), zOrder_.end(), window);
        return it == zOrder_.end() ? -1 : static_cast<int>(it - zOrder_.begin());
    }

    bool setForeground(void* window) override
    {
        log_->push_back("foreground " + nameOf(window));
        if (!accept || windows_.count(window) == 0)
            return false;
        if (switchOnAccept)
            activate(window);
        return true;
    }

private:
    std::shared_ptr<Log> log_;
    std::map<void*, Window> windows_;
    std::vector<void*> zOrder_;
    void* foreground_ = nullptr;
};

/// Doble de la superficie: anota «show», «hide» y «destroy» con el nombre de la ventana y mantiene al doble del sistema
/// al día (visible, destruida).
class FakeSurface final : public EditorSurface
{
public:
    FakeSurface(std::shared_ptr<FakeWindows> windows, std::shared_ptr<Log> log, void* handle, std::string name,
                EditorFrame frameKind, int x, int y)
        : windows_(std::move(windows)), log_(std::move(log)), handle_(handle), name_(std::move(name)),
          frame_(frameKind), x_(x), y_(y)
    {
    }

    ~FakeSurface() override
    {
        log_->push_back("destroy " + name_);
        windows_->remove(handle_);
    }

    FakeSurface(const FakeSurface&) = delete;
    FakeSurface& operator=(const FakeSurface&) = delete;

    void* nativeWindowHandle() const override
    {
        return handle_;
    }

    void* pluginParentHandle() const override
    {
        return nullptr;
    }

    void setTopLeftPosition(int x, int y) override
    {
        x_ = x;
        y_ = y;
    }

    void setVisible(bool visible, bool) override
    {
        if (visible != visible_)
            log_->push_back(std::string(visible ? "show " : "hide ") + name_);
        visible_ = visible;
        windows_->at(handle_).visible = visible;
    }

    bool applyFocus(bool) override
    {
        return false;
    }

    EditorPlacement placement() const override
    {
        EditorPlacement p;
        p.x = x_;
        p.y = y_;
        p.width = 800;
        p.height = 500 + hostBarHeight();
        p.fullscreen = false;
        p.frame = frame_;
        p.window = numberOf(handle_);
        return p;
    }

    EditorResizeResult resizeContent(int, int) override
    {
        return {};
    }

    EditorFrameInsets frameInsets() const override
    {
        return {};
    }

    EditorPlacement arrange(int x, int y, int, int, const EditorFitOptions&) override
    {
        x_ = x;
        y_ = y;
        return placement();
    }

    EditorSizeReport editorSize() const override
    {
        EditorSizeReport report;
        report.size.width = 800;
        report.size.height = 500;
        return report;
    }

    bool contentScaleRejected() const override
    {
        return scaleRejected;
    }

    EditorSurfaceInfo info() const override
    {
        EditorSurfaceInfo result;
        result.api = "ws183-fake";
        result.contentWidth = 800;
        result.contentHeight = 500;
        return result;
    }

    EditorFrame frame() const override
    {
        return frame_;
    }

    int hostBarHeight() const override
    {
        return frame_ == EditorFrame::None ? 0 : kEditorHostBarHeight;
    }

    bool scaleRejected = false; ///< WS-115: el host recrea la ventana sin escala

private:
    std::shared_ptr<FakeWindows> windows_;
    std::shared_ptr<Log> log_;
    void* handle_;
    std::string name_;
    EditorFrame frame_;
    int x_;
    int y_;
    bool visible_ = false;
};

/// Doble de la instancia: crea FakeSurface con el handle y el nombre fijados y la registra en el doble del sistema con
/// la dueña pedida (EditorSurfaceOptions::ownerWindow, WS-123), oculta y encima de todas.
class FakeInstance final : public HostedPluginInstance
{
public:
    FakeInstance(std::shared_ptr<FakeWindows> windows, std::shared_ptr<Log> log, void* handle, std::string name)
        : windows_(std::move(windows)), log_(std::move(log)), handle_(handle), name_(std::move(name))
    {
        description_.ref.name = name_;
        description_.hasEditor = true;
    }

    const PluginDescription& description() const noexcept override
    {
        return description_;
    }
    ParameterModel& parameters() noexcept override
    {
        return parameters_;
    }
    bool prepare(const ProcessSetup&) override
    {
        return true;
    }
    void release() override
    {
    }
    void process(AudioBlock&, std::span<const ParamEvent>) noexcept override
    {
    }
    int latencySamples() const noexcept override
    {
        return 0;
    }
    std::optional<PluginState> getState() override
    {
        return std::nullopt;
    }
    bool setState(const PluginState&) override
    {
        return false;
    }
    bool hasEditor() const override
    {
        return true;
    }
    double tailSeconds() const noexcept override
    {
        return 0.0;
    }
    void setEventListener(PluginEventListener*) override
    {
    }
    void dispatchPendingEvents() override
    {
    }
    bool isPrepared() const noexcept override
    {
        return false;
    }
    ProcessSetup currentSetup() const override
    {
        return {};
    }
    std::int64_t lastStateCallMicros() const noexcept override
    {
        return 0;
    }

    std::unique_ptr<EditorSurface> createEditorSurface(const EditorSurfaceOptions& options,
                                                       EditorSurfaceClient& surfaceClient, std::string&) override
    {
        windows_->add(handle_, name_, fakeHandle(static_cast<std::uintptr_t>(options.ownerWindow)), false);
        auto surface =
            std::make_unique<FakeSurface>(windows_, log_, handle_, name_, options.frame, options.x, options.y);
        lastSurface = surface.get();
        client = &surfaceClient;
        ++surfacesCreated;
        return surface;
    }

    EditorSurfaceClient* client = nullptr; ///< el de la última superficie (la X, «Cerrar», peticiones del plugin)
    FakeSurface* lastSurface = nullptr;    ///< la última creada (puede estar ya destruida)
    int surfacesCreated = 0;

private:
    std::shared_ptr<FakeWindows> windows_;
    std::shared_ptr<Log> log_;
    void* handle_;
    std::string name_;
    PluginDescription description_;
    test::NullParameterModel parameters_;
};

/// El host real con los dobles: «app» (la ventana principal de BacklineDSP) y «carpeta» (otra aplicación, encima de la
/// app); cada editor que se abre se llama «plN» y su handle es falso.
struct HostRig
{
    HostRig()
    {
        windows->add(app, "app");
        windows->add(folder, "carpeta"); // encima de la app, como la carpeta del dueño
        host = std::make_unique<JucePluginEditorHost>(
            [this](PluginId id) -> PluginInstance*
            {
                const auto it = instances.find(id.value);
                return it == instances.end() ? nullptr : it->second.get();
            });
        host->setDisplayProvider(
            [] { return std::vector<EditorDisplay>{{0, 0, 1920, 1080, 0, 0, 1920, 1040, 1.0, true}}; });
        host->setForegroundSystem(windows);
    }

    ~HostRig()
    {
        host.reset(); // cierra las ventanas que queden con las instancias aún vivas
    }

    HostRig(const HostRig&) = delete;
    HostRig& operator=(const HostRig&) = delete;

    /// Abre el editor de `id` (flotante por defecto: marco nativo, tamaño propio) con la app como dueña.
    void* open(std::uint32_t id, EditorFrame frame = EditorFrame::Native, bool owned = true)
    {
        void* handle = fakeHandle(0x183000 + id * 0x10);
        auto& instance = instances[id];
        if (instance == nullptr)
            instance = std::make_unique<FakeInstance>(windows, log, handle, "pl" + std::to_string(id));
        EditorPlacement placement;
        placement.x = 100 + static_cast<int>(id) * 40;
        placement.y = 120;
        placement.display = 0;
        placement.fullscreen = false;
        placement.frame = frame;
        placement.fit = EditorFit::None;
        if (frame == EditorFrame::None) // el hueco de la pantalla del plugin
        {
            placement.width = 900;
            placement.height = 560;
            placement.fit = EditorFit::Auto;
        }
        EditorFocus focus;
        focus.ownerWindow = owned ? numberOf(app) : 0;
        REQUIRE(host->open(PluginId{id}, placement, focus).ok);
        return handle;
    }

    std::size_t mark() const
    {
        return log->size();
    }

    std::vector<std::string> since(std::size_t from) const
    {
        return {log->begin() + static_cast<std::ptrdiff_t>(from), log->end()};
    }

    std::shared_ptr<Log> log = std::make_shared<Log>();
    std::shared_ptr<FakeWindows> windows = std::make_shared<FakeWindows>(log);
    void* app = fakeHandle(0x1830A0);
    void* folder = fakeHandle(0x1830F0);
    std::map<std::uint32_t, std::unique_ptr<FakeInstance>> instances;
    std::unique_ptr<JucePluginEditorHost> host; ///< el último: se destruye antes que las instancias
};

/// Posición de `entry` en `log`; -1 si no está.
int indexIn(const std::vector<std::string>& log, const std::string& entry)
{
    const auto it = std::find(log.begin(), log.end(), entry);
    return it == log.end() ? -1 : static_cast<int>(it - log.begin());
}

bool anyForeground(const std::vector<std::string>& log)
{
    return std::any_of(log.begin(), log.end(), [](const std::string& e) { return e.rfind("foreground ", 0) == 0; });
}

std::string joined(const std::vector<std::string>& log)
{
    std::string text;
    for (const auto& e : log)
        text += (text.empty() ? "" : " | ") + e;
    return text;
}

ForegroundHandoff closingHasForeground()
{
    ForegroundHandoff h;
    h.enabled = true;
    h.foregroundIsWindow = true;
    h.hasOwner = true;
    h.ownerVisible = true;
    h.ownerEnabled = true;
    return h;
}

ForegroundCandidate floating(std::uintptr_t handle, int zIndex)
{
    ForegroundCandidate c;
    c.window = fakeHandle(handle);
    c.zIndex = zIndex;
    c.visible = true;
    c.enabled = true;
    return c;
}

/// QA (H3): fija (o quita, con nullptr) una variable de entorno mientras vive y deja la que hubiera al salir, pase lo
/// que pase. Así ningún caso depende del orden ni del entorno de quien lanza los tests.
class ScopedEnvVar
{
public:
    ScopedEnvVar(const char* name, const char* value) : name_(name), previous_(getEnv(name))
    {
        if (value != nullptr)
            setEnv(name_, value);
        else
            unsetEnv(name_);
    }

    ~ScopedEnvVar()
    {
        if (previous_.empty())
            unsetEnv(name_);
        else
            setEnv(name_, previous_);
    }

    ScopedEnvVar(const ScopedEnvVar&) = delete;
    ScopedEnvVar& operator=(const ScopedEnvVar&) = delete;

private:
    const char* name_;
    std::string previous_;
};

/// QA (H3): fija el interruptor de la cesión mientras vive y deja el que hubiera al salir.
class ScopedHandoffOption
{
public:
    explicit ScopedHandoffOption(bool enabled) : previous_(JucePluginEditorHost::setForegroundHandoffEnabled(enabled))
    {
    }

    ~ScopedHandoffOption()
    {
        JucePluginEditorHost::setForegroundHandoffEnabled(previous_);
    }

    ScopedHandoffOption(const ScopedHandoffOption&) = delete;
    ScopedHandoffOption& operator=(const ScopedHandoffOption&) = delete;

private:
    bool previous_;
};

/// Líneas «Cesión del primer plano no confirmada…» que quedan en el registro del guardián (se vacía al leerlo; las
/// demás se descartan).
std::vector<std::string> takeHandoffLog()
{
    std::vector<std::string> lines;
    for (auto& line : JucePluginEditorHost::takeForegroundLog())
        if (line.rfind("Cesión del primer plano no confirmada", 0) == 0)
            lines.push_back(std::move(line));
    return lines;
}
} // namespace

//======================================================================================================================
// Decisión pura
//======================================================================================================================
TEST_CASE("ws183 logic: when nothing is touched, and the owner, ownerless and navigation rules", "[ws183][logic]")
{
    const std::vector<ForegroundCandidate> none;
    CHECK(decideForegroundHandoff(closingHasForeground(), none).target == ForegroundTarget::Owner);

    auto owned = closingHasForeground(); // un menú o un diálogo del plugin que la ventana posee
    owned.foregroundIsWindow = false;
    owned.foregroundIsOwned = true;
    CHECK(decideForegroundHandoff(owned, none).target == ForegroundTarget::Owner);

    auto foreign =
        closingHasForeground(); // el primer plano es de otra aplicación (o de la propia app: ojo, «Cerrar todas»)
    foreign.foregroundIsWindow = false;
    CHECK(decideForegroundHandoff(foreign, none).target == ForegroundTarget::None);
    CHECK(decideForegroundHandoff(foreign, {floating(0x10, 0)}).target == ForegroundTarget::None);

    auto minimised = closingHasForeground();
    minimised.ownerMinimised = true;
    CHECK(decideForegroundHandoff(minimised, none).target == ForegroundTarget::None);
    CHECK(decideForegroundHandoff(minimised, {floating(0x10, 0)}).target == ForegroundTarget::None);

    auto hidden = closingHasForeground();
    hidden.ownerVisible = false;
    CHECK(decideForegroundHandoff(hidden, none).target == ForegroundTarget::None);

    // Sin dueña conocida (clientes remotos: EditorCommands no aplica ownerWindow; propiedad soltada, ADR-0009): de
    // flotante a flotante sí (QA, H2); si era la última, nada (no hay principal conocida a la que ceder).
    auto ownerless = closingHasForeground();
    ownerless.hasOwner = false;
    ownerless.ownerVisible = false;
    ownerless.ownerEnabled = false;
    const auto toOther = decideForegroundHandoff(ownerless, {floating(0x10, 0)});
    CHECK(toOther.target == ForegroundTarget::Floating);
    CHECK(toOther.window == fakeHandle(0x10));
    CHECK(decideForegroundHandoff(ownerless, none).target == ForegroundTarget::None);

    // Navegación (Anterior/Siguiente, QA H1): al editor siguiente si está a la vista; nunca a la principal.
    auto navigation = closingHasForeground();
    navigation.ownerAllowed = false;
    const auto toNext = decideForegroundHandoff(navigation, {floating(0x20, 1)});
    CHECK(toNext.target == ForegroundTarget::Floating);
    CHECK(toNext.window == fakeHandle(0x20));
    CHECK(decideForegroundHandoff(navigation, none).target == ForegroundTarget::None);

    auto guard = closingHasForeground(); // la guarda de la apertura sin foco (WS-012) lo devolvió
    guard.guardRefused = true;
    CHECK(decideForegroundHandoff(guard, none).target == ForegroundTarget::None);

    auto off = closingHasForeground(); // BACKLINEDSP_NO_FOREGROUND_HANDOFF=1
    off.enabled = false;
    CHECK(decideForegroundHandoff(off, none).target == ForegroundTarget::None);

    auto disabled = closingHasForeground(); // la principal deshabilitada (un diálogo modal nativo de la app)
    disabled.ownerEnabled = false;
    CHECK(decideForegroundHandoff(disabled, none).target == ForegroundTarget::None);
    const auto toFloating = decideForegroundHandoff(disabled, {floating(0x10, 0)});
    CHECK(toFloating.target == ForegroundTarget::Floating);
    CHECK(toFloating.window == fakeHandle(0x10));
}

TEST_CASE("ws183 logic: with other floating editors the highest one wins, otherwise the main window", "[ws183][logic]")
{
    const auto h = closingHasForeground();
    const auto one = decideForegroundHandoff(h, {floating(0x10, 3)});
    CHECK(one.target == ForegroundTarget::Floating);
    CHECK(one.window == fakeHandle(0x10));

    const auto highest = decideForegroundHandoff(h, {floating(0x10, 5), floating(0x20, 2), floating(0x30, 7)});
    CHECK(highest.target == ForegroundTarget::Floating);
    CHECK(highest.window == fakeHandle(0x20));

    // Candidatas que no sirven: oculta, minimizada, deshabilitada, fuera del orden Z, sin handle, o a evitar (sobre los
    // controles de directo, u ocultándose en la misma pasada: editor.hide por PÁNICO). Si no queda ninguna, la
    // principal.
    auto hiddenOne = floating(0x11, 0);
    hiddenOne.visible = false;
    auto minimisedOne = floating(0x12, 1);
    minimisedOne.minimised = true;
    auto disabledOne = floating(0x13, 2);
    disabledOne.enabled = false;
    auto outOfZ = floating(0x14, -1);
    auto noHandle = floating(0, 3);
    auto avoided = floating(0x15, 4);
    avoided.avoid = true;
    const std::vector<ForegroundCandidate> useless{hiddenOne, minimisedOne, disabledOne, outOfZ, noHandle, avoided};
    CHECK(decideForegroundHandoff(h, useless).target == ForegroundTarget::Owner);

    auto mixed = useless;
    mixed.push_back(floating(0x16, 9)); // la única que sirve, aunque esté más abajo
    const auto pick = decideForegroundHandoff(h, mixed);
    CHECK(pick.target == ForegroundTarget::Floating);
    CHECK(pick.window == fakeHandle(0x16));
}

TEST_CASE("ws183 logic: observing the foreground, the owner chain and the main window", "[ws183][logic]")
{
    auto log = std::make_shared<Log>();
    FakeWindows windows(log);
    void* app = fakeHandle(0xA0);
    void* folder = fakeHandle(0xF0);
    void* editor = fakeHandle(0xE0);
    void* dialog = fakeHandle(0xD0);
    void* menu = fakeHandle(0xC0);
    windows.add(app, "app");
    windows.add(folder, "carpeta");
    windows.add(editor, "pl1", app);
    windows.add(dialog, "dialogo", editor); // del plugin, owned por el editor
    windows.add(menu, "menu", dialog);      // un menú del diálogo

    windows.activate(editor);
    auto seen = observeForegroundHandoff(windows, editor, true, false);
    CHECK(seen.foregroundIsWindow);
    CHECK_FALSE(seen.foregroundIsOwned);
    CHECK(seen.hasOwner);
    CHECK(seen.ownerVisible);
    CHECK(seen.ownerEnabled);
    CHECK_FALSE(seen.ownerMinimised);

    windows.activate(menu); // dos pasos por la cadena de dueñas
    seen = observeForegroundHandoff(windows, editor, true, false);
    CHECK_FALSE(seen.foregroundIsWindow);
    CHECK(seen.foregroundIsOwned);

    windows.activate(app); // la dueña tiene el primer plano: no es «suya»
    seen = observeForegroundHandoff(windows, editor, true, false);
    CHECK_FALSE(seen.foregroundIsWindow);
    CHECK_FALSE(seen.foregroundIsOwned);

    windows.activate(folder);
    seen = observeForegroundHandoff(windows, editor, true, false);
    CHECK_FALSE(seen.foregroundIsWindow);
    CHECK_FALSE(seen.foregroundIsOwned);
    CHECK(decideForegroundHandoff(seen, {}).target == ForegroundTarget::None);

    windows.at(app).minimised = true;
    windows.activate(editor);
    seen = observeForegroundHandoff(windows, editor, false, true); // `enabled` y `guardRefused` se copian
    CHECK(seen.ownerMinimised);
    CHECK_FALSE(seen.enabled);
    CHECK(seen.guardRefused);

    // Un ciclo de dueñas (no ocurre en Windows) no cuelga la observación.
    void* a = fakeHandle(0x1);
    void* b = fakeHandle(0x2);
    windows.add(a, "a", b);
    windows.add(b, "b", a);
    windows.activate(a);
    seen = observeForegroundHandoff(windows, editor, true, false);
    CHECK_FALSE(seen.foregroundIsOwned);

    // Sin ventana, nada.
    seen = observeForegroundHandoff(windows, nullptr, true, false);
    CHECK_FALSE(seen.foregroundIsWindow);
    CHECK_FALSE(seen.hasOwner);
    CHECK(log->empty()); // observar nunca cede
}

//======================================================================================================================
// El host real con dobles: el orden «ceder -> destruir u ocultar» en cada vía
//======================================================================================================================
TEST_CASE("ws183 host: closing the last floating editor that has the foreground hands it to the main window first",
          "[ws183][host]")
{
    ScopedJuceRuntime juce;
    HostRig rig;
    void* editor = rig.open(1);
    rig.windows->activate(editor); // el usuario está en la flotante; la carpeta queda entre ella y la app
    REQUIRE(rig.windows->zIndex(rig.folder) < rig.windows->zIndex(rig.app));
    const auto before = JucePluginEditorHost::foregroundHandoffs();
    const auto mark = rig.mark();

    const int via = GENERATE(0, 1, 2, 3);
    const char* const vias[] = {
        "editor.close (también el remoto, MIDI y quitar el plugin o la sesión)",
        "la X del marco y «Cerrar» de la barra de host: onSurfaceAction(Close) -> postAction -> close",
        "el plugin pide cerrar su ventana (CLAP closed)", "closeAll"};
    if (via == 0)
        rig.host->close(PluginId{1});
    else if (via == 1)
    {
        rig.instances[1]->client->onSurfaceAction(EditorAction::Close);
        juce.runFor(100);
    }
    else if (via == 2)
    {
        rig.instances[1]->client->onSurfaceRequest(EditorSurfaceRequest::Close);
        juce.runFor(100);
    }
    else
        rig.host->closeAll();
    const auto log = rig.since(mark);
    INFO(vias[via] << ": " << joined(log));
    CHECK(rig.host->visibility(PluginId{1}) == EditorVisibility::Closed);
    REQUIRE(indexIn(log, "foreground app") >= 0);
    CHECK(indexIn(log, "foreground app") < indexIn(log, "destroy pl1"));
    CHECK(rig.windows->foreground() == rig.app);
    CHECK(JucePluginEditorHost::foregroundHandoffs() == before + 1);
}

TEST_CASE("ws183 host: with two floating editors the other one keeps the foreground and the second close returns to "
          "the main window",
          "[ws183][host]")
{
    ScopedJuceRuntime juce;
    HostRig rig;
    void* first = rig.open(1);
    void* second = rig.open(2);
    rig.windows->activate(first); // orden Z: pl1, pl2, carpeta, app
    REQUIRE(rig.windows->zIndex(first) < rig.windows->zIndex(second));
    REQUIRE(rig.windows->zIndex(second) < rig.windows->zIndex(rig.folder));
    const auto before = JucePluginEditorHost::foregroundHandoffs();

    // La primera, con la X: queda delante la otra flotante (lo que ya se veía bien).
    auto mark = rig.mark();
    rig.instances[1]->client->onSurfaceAction(EditorAction::Close);
    juce.runFor(100);
    auto log = rig.since(mark);
    INFO(joined(log));
    REQUIRE(indexIn(log, "foreground pl2") >= 0);
    CHECK(indexIn(log, "foreground pl2") < indexIn(log, "destroy pl1"));
    CHECK(indexIn(log, "foreground app") < 0);
    CHECK(rig.windows->foreground() == second);

    // La segunda (la última), con «Cerrar»: vuelve a la principal, no a la carpeta.
    mark = rig.mark();
    rig.instances[2]->client->onSurfaceAction(EditorAction::Close);
    juce.runFor(100);
    log = rig.since(mark);
    INFO(joined(log));
    REQUIRE(indexIn(log, "foreground app") >= 0);
    CHECK(indexIn(log, "foreground app") < indexIn(log, "destroy pl2"));
    CHECK(rig.windows->foreground() == rig.app);
    CHECK(JucePluginEditorHost::foregroundHandoffs() == before + 2);
}

TEST_CASE("ws183 host: of several floating editors the highest in the Z order gets the foreground", "[ws183][host]")
{
    ScopedJuceRuntime juce;
    HostRig rig;
    void* first = rig.open(1);
    rig.open(2);
    void* third = rig.open(3);
    rig.windows->raise(third);
    rig.windows->activate(first); // orden Z: pl1, pl3, pl2, carpeta, app
    const auto mark = rig.mark();
    rig.host->close(PluginId{1});
    const auto log = rig.since(mark);
    INFO(joined(log));
    CHECK(indexIn(log, "foreground pl3") >= 0);
    CHECK(indexIn(log, "foreground pl3") < indexIn(log, "destroy pl1"));
    CHECK(rig.windows->foreground() == third);
}

TEST_CASE("ws183 host: hiding a floating editor that has the foreground hands it to the main window first",
          "[ws183][host]")
{
    // editor.hide: el ocultado por tapar PÁNICO (WS-179) y la petición del plugin. Aunque haya otra flotante, a la
    // principal: el motor no sabe si la otra también está sobre los controles de directo o se oculta en la misma
    // pasada.
    ScopedJuceRuntime juce;
    HostRig rig;
    void* first = rig.open(1);
    const bool withAnother = GENERATE(false, true);
    if (withAnother)
        rig.open(2);
    rig.windows->activate(first);
    const auto mark = rig.mark();
    const bool byPlugin = GENERATE(false, true);
    if (byPlugin)
    {
        rig.instances[1]->client->onSurfaceRequest(EditorSurfaceRequest::Hide);
        juce.runFor(100);
    }
    else
        rig.host->hide(PluginId{1});
    const auto log = rig.since(mark);
    INFO((withAnother ? "con otra flotante visible; " : "sola; ") +
         std::string(byPlugin ? "lo pide el plugin" : "editor.hide") + ": " + joined(log));
    CHECK(rig.host->visibility(PluginId{1}) == EditorVisibility::Hidden);
    REQUIRE(indexIn(log, "foreground app") >= 0);
    CHECK(indexIn(log, "foreground app") < indexIn(log, "hide pl1"));
    CHECK(indexIn(log, "foreground pl2") < 0);
    CHECK(rig.windows->foreground() == rig.app);
}

TEST_CASE("ws183 host: with the foreground in another application or already in the main window nothing is touched",
          "[ws183][host]")
{
    ScopedJuceRuntime juce;
    HostRig rig;
    void* editor = rig.open(1);
    rig.open(2);
    rig.windows->activate(editor);
    // Otra aplicación (la carpeta) o la propia app (el clic en el ojo o en «Cerrar todas» ya la activó).
    const bool inFolder = GENERATE(true, false);
    void* holder = inFolder ? rig.folder : rig.app;
    rig.windows->activate(holder);
    const auto before = JucePluginEditorHost::foregroundHandoffs();
    const auto mark = rig.mark();
    rig.host->hide(PluginId{2});
    rig.host->close(PluginId{1});
    rig.host->closeAll();
    const auto log = rig.since(mark);
    INFO((inFolder ? "carpeta: " : "app: ") + joined(log));
    CHECK_FALSE(anyForeground(log));
    CHECK(indexIn(log, "destroy pl1") >= 0);
    CHECK(indexIn(log, "destroy pl2") >= 0);
    CHECK(rig.windows->foreground() == holder);
    CHECK(JucePluginEditorHost::foregroundHandoffs() == before);
}

TEST_CASE("ws183 host: with the main window minimised or hidden nothing is touched", "[ws183][host]")
{
    // Límite declarado: la principal fuera de la vista; entonces elige Windows (puede ser otra aplicación).
    ScopedJuceRuntime juce;
    HostRig rig;
    const bool minimised = GENERATE(true, false);
    void* editor = rig.open(1);
    rig.open(2); // aunque quede otra flotante
    if (minimised)
        rig.windows->at(rig.app).minimised = true;
    else
        rig.windows->at(rig.app).visible = false;
    rig.windows->activate(editor);
    const auto before = JucePluginEditorHost::foregroundHandoffs();
    const auto mark = rig.mark();
    rig.host->close(PluginId{1});
    const auto log = rig.since(mark);
    INFO((minimised ? "minimizada: " : "oculta: ") + joined(log));
    CHECK_FALSE(anyForeground(log));
    CHECK(indexIn(log, "destroy pl1") >= 0);
    CHECK(JucePluginEditorHost::foregroundHandoffs() == before);
}

TEST_CASE("ws183 host: without a known main window the foreground goes to another floating editor, and the last one "
          "touches nothing",
          "[ws183][host]")
{
    // QA (H2): flotantes sin ownerWindow (clientes remotos: EditorCommands.cpp no lo aplica; propiedad soltada).
    ScopedJuceRuntime juce;
    HostRig rig;
    void* first = rig.open(1, EditorFrame::Native, false);
    void* second = rig.open(2, EditorFrame::Native, false);
    REQUIRE(rig.windows->ownerOf(first) == nullptr);
    rig.windows->activate(first);
    const auto before = JucePluginEditorHost::foregroundHandoffs();

    auto mark = rig.mark();
    rig.instances[1]->client->onSurfaceAction(EditorAction::Close); // la X
    juce.runFor(100);
    auto log = rig.since(mark);
    INFO("primera: " + joined(log));
    REQUIRE(indexIn(log, "foreground pl2") >= 0);
    CHECK(indexIn(log, "foreground pl2") < indexIn(log, "destroy pl1"));
    CHECK(rig.windows->foreground() == second);

    // La última: no hay principal conocida a la que ceder; no se toca nada (elige Windows).
    mark = rig.mark();
    rig.instances[2]->client->onSurfaceAction(EditorAction::Close);
    juce.runFor(100);
    log = rig.since(mark);
    INFO("la última: " + joined(log));
    CHECK_FALSE(anyForeground(log));
    CHECK(indexIn(log, "destroy pl2") >= 0);
    CHECK(JucePluginEditorHost::foregroundHandoffs() == before + 1);
}

TEST_CASE("ws183 host: Previous and Next hand the foreground to the editor that is shown next, never to the main "
          "window",
          "[ws183][host]")
{
    // QA (H1): AudioHost::navigate abre (o muestra) el editor siguiente sin primer plano y después oculta el actual con
    // hideForNavigation: el primer plano, si era del actual, pasa al siguiente.
    ScopedJuceRuntime juce;
    HostRig rig;
    void* current = rig.open(1);
    rig.open(3); // otra flotante, más alta en el orden Z: no es el destino de la navegación
    rig.windows->activate(current);
    void* next = rig.open(2);                            // lo que hace navigate: open(target, sin primer plano)
    rig.windows->raise(fakeHandle(0x183000 + 3 * 0x10)); // la otra, la más alta
    REQUIRE(rig.windows->zIndex(fakeHandle(0x183000 + 3 * 0x10)) < rig.windows->zIndex(next));
    const auto before = JucePluginEditorHost::foregroundHandoffs();

    SECTION("the current editor had the foreground: it goes to the next one, before hiding")
    {
        const auto mark = rig.mark();
        rig.host->hideForNavigation(PluginId{1}, PluginId{2});
        const auto log = rig.since(mark);
        INFO(joined(log));
        CHECK(rig.host->visibility(PluginId{1}) == EditorVisibility::Hidden);
        REQUIRE(indexIn(log, "foreground pl2") >= 0);
        CHECK(indexIn(log, "foreground pl2") < indexIn(log, "hide pl1"));
        CHECK(indexIn(log, "foreground app") < 0);
        CHECK(indexIn(log, "foreground pl3") < 0);
        CHECK(rig.windows->foreground() == next);
        CHECK(JucePluginEditorHost::foregroundHandoffs() == before + 1);
    }
    SECTION("the foreground was elsewhere: nothing is touched")
    {
        rig.windows->activate(rig.folder);
        const auto mark = rig.mark();
        rig.host->hideForNavigation(PluginId{1}, PluginId{2});
        const auto log = rig.since(mark);
        INFO(joined(log));
        CHECK_FALSE(anyForeground(log));
        CHECK(indexIn(log, "hide pl1") >= 0);
        CHECK(rig.windows->foreground() == rig.folder);
    }
    SECTION("the next editor is not on screen: nothing, never the main window")
    {
        rig.host->hide(PluginId{2}); // no tiene el primer plano: no cede nada
        const auto mark = rig.mark();
        rig.host->hideForNavigation(PluginId{1}, PluginId{2});
        const auto log = rig.since(mark);
        INFO(joined(log));
        CHECK_FALSE(anyForeground(log));
        CHECK(indexIn(log, "hide pl1") >= 0);
    }
}

TEST_CASE("ws183 host: a dialog owned by the editor counts as the editor and the docked editor is not a candidate",
          "[ws183][host]")
{
    ScopedJuceRuntime juce;
    HostRig rig;
    void* editor = rig.open(1);
    rig.open(2, EditorFrame::None); // el editor del hueco de la pantalla del plugin: parte de la ventana principal
    void* dialog = fakeHandle(0x183DD0);
    rig.windows->add(dialog, "dialogo", editor); // diálogo del plugin, owned por la flotante
    rig.windows->activate(dialog);
    const auto mark = rig.mark();
    rig.host->close(PluginId{1});
    const auto log = rig.since(mark);
    INFO(joined(log));
    CHECK(indexIn(log, "foreground app") >= 0);
    CHECK(indexIn(log, "foreground app") < indexIn(log, "destroy pl1"));
    CHECK(indexIn(log, "foreground pl2") < 0);
}

TEST_CASE("ws183 host: the recreation after a rejected scale hands the foreground over before destroying",
          "[ws183][host]")
{
    // WS-115: la ventana se destruye y se vuelve a crear sin escala; la nueva se abre sin activación.
    ScopedJuceRuntime juce;
    HostRig rig;
    void* editor = rig.open(1);
    rig.windows->activate(editor);
    rig.instances[1]->lastSurface->scaleRejected = true;
    const auto mark = rig.mark();
    EditorPlacement placement;
    placement.x = 300;
    placement.y = 200;
    placement.fullscreen = false;
    placement.fit = EditorFit::None;
    REQUIRE(rig.host->showAt(PluginId{1}, placement, EditorFocus{}).ok);
    const auto log = rig.since(mark);
    INFO(joined(log));
    CHECK(rig.instances[1]->surfacesCreated == 2);
    REQUIRE(indexIn(log, "foreground app") >= 0);
    CHECK(indexIn(log, "foreground app") < indexIn(log, "destroy pl1"));
}

TEST_CASE("ws183 host: the handoff can be turned off and an unconfirmed handoff is logged and not retried",
          "[ws183][host]")
{
    // QA (H3): el entorno y el interruptor se fijan y se restauran con RAII; el caso no depende del orden ni del
    // entorno de quien lanza los tests (con BACKLINEDSP_NO_FOREGROUND_HANDOFF=1 fuera, este caso pasa igual y lo deja
    // como estaba).
    ScopedJuceRuntime juce;
    const ScopedHandoffOption on(true);
    {
        const ScopedEnvVar off("BACKLINEDSP_NO_FOREGROUND_HANDOFF", "1");
        CHECK_FALSE(JucePluginEditorHost::foregroundHandoffEnabled());
    }
    const ScopedEnvVar clean("BACKLINEDSP_NO_FOREGROUND_HANDOFF", nullptr); // hasta el final del caso, rig incluido
    CHECK(JucePluginEditorHost::foregroundHandoffEnabled());

    HostRig rig;
    void* editor = rig.open(1);
    rig.windows->activate(editor);
    (void)takeHandoffLog(); // el registro es del proceso: lo que dejaran casos anteriores
    const auto before = JucePluginEditorHost::foregroundHandoffs();
    const auto unconfirmedBefore = JucePluginEditorHost::foregroundHandoffsUnconfirmed();

    SECTION("off: as before WS-183")
    {
        {
            const ScopedHandoffOption off(false);
            CHECK_FALSE(JucePluginEditorHost::foregroundHandoffEnabled());
            const auto mark = rig.mark();
            rig.host->close(PluginId{1});
            const auto log = rig.since(mark);
            INFO(joined(log));
            CHECK_FALSE(anyForeground(log));
            CHECK(indexIn(log, "destroy pl1") >= 0);
        }
        CHECK(JucePluginEditorHost::foregroundHandoffEnabled()); // restaurado al salir del ámbito
        CHECK(JucePluginEditorHost::foregroundHandoffsUnconfirmed() == unconfirmedBefore);
        CHECK(takeHandoffLog().empty());
    }
    SECTION("the system refuses: logged once, not retried, the window is still destroyed")
    {
        rig.windows->accept = false;
        const auto mark = rig.mark();
        rig.host->close(PluginId{1});
        const auto log = rig.since(mark);
        INFO(joined(log));
        CHECK(std::count(log.begin(), log.end(), std::string("foreground app")) == 1); // una sola petición
        CHECK(indexIn(log, "destroy pl1") >= 0);
        CHECK(rig.host->visibility(PluginId{1}) == EditorVisibility::Closed);
        CHECK(JucePluginEditorHost::foregroundHandoffsUnconfirmed() == unconfirmedBefore + 1);
        const auto lines = takeHandoffLog();
        REQUIRE(lines.size() == 1);
        CHECK(lines[0].find("rechazó") != std::string::npos);
    }
    SECTION("accepted but the foreground did not move: logged once, not retried")
    {
        rig.windows->switchOnAccept = false; // la activación queda pendiente en otro hilo (colas unidas)
        const auto mark = rig.mark();
        rig.host->close(PluginId{1});
        const auto log = rig.since(mark);
        INFO(joined(log));
        CHECK(std::count(log.begin(), log.end(), std::string("foreground app")) == 1);
        CHECK(indexIn(log, "destroy pl1") >= 0);
        CHECK(JucePluginEditorHost::foregroundHandoffsUnconfirmed() == unconfirmedBefore + 1);
        const auto lines = takeHandoffLog();
        REQUIRE(lines.size() == 1);
        CHECK(lines[0].find("aceptó") != std::string::npos);
    }
    CHECK(JucePluginEditorHost::foregroundHandoffs() == before);
    CHECK(JucePluginEditorHost::foregroundHandoffEnabled());
}

//======================================================================================================================
// [.][ws183-demo]: recorrido legible para 08-funcionamiento (oculto; sin ventanas: el host real con los dobles)
//======================================================================================================================
TEST_CASE("ws183 demo: where the foreground goes in each way of closing or hiding a floating editor", "[.][ws183-demo]")
{
    ScopedJuceRuntime juce;
    const auto say = [](const std::string& line) { std::cout << "[08] " << line << std::endl; };
    const auto report = [&](HostRig& rig, const std::string& scenario, std::size_t mark)
    {
        const auto events = rig.since(mark);
        const auto* holder = rig.windows->foreground();
        say(scenario + " | eventos: " + (events.empty() ? std::string("(ninguno)") : joined(events)) +
            " | primer plano final: " +
            (holder == nullptr ? std::string("ninguno (lo elegiría Windows)")
                               : rig.windows->nameOf(rig.windows->foreground())));
    };
    say("Host de editores real (JucePluginEditorHost) con dobles de instancia, superficie y sistema de ventanas: «app» "
        "es la ventana principal de BacklineDSP (dueña de las flotantes) y «carpeta» otra aplicación, por encima de la "
        "app; el usuario está en la flotante (la ha tocado) salvo donde se dice. El doble no imita la elección de "
        "Windows: sin cesión, «ninguno» significa que la elegiría el SO (con la carpeta debajo, la carpeta).");
    {
        HostRig rig;
        rig.windows->activate(rig.open(1));
        auto mark = rig.mark();
        rig.instances[1]->client->onSurfaceAction(EditorAction::Close); // la X del marco
        juce.runFor(100);
        report(rig, "1 · Una flotante, se cierra con la X del marco", mark);
    }
    {
        HostRig rig;
        rig.windows->activate(rig.open(1));
        auto mark = rig.mark();
        rig.instances[1]->client->onSurfaceAction(EditorAction::Close); // «Cerrar» de la barra de host: misma acción
        juce.runFor(100);
        report(rig, "2 · Una flotante, se cierra con «Cerrar» de la barra gris (misma acción Close que la X)", mark);
    }
    {
        HostRig rig;
        void* first = rig.open(1);
        rig.open(2);
        rig.windows->activate(first);
        auto mark = rig.mark();
        rig.instances[1]->client->onSurfaceAction(EditorAction::Close);
        juce.runFor(100);
        report(rig, "3a · Dos flotantes, se cierra con la X la activa", mark);
        mark = rig.mark();
        rig.instances[2]->client->onSurfaceAction(EditorAction::Close);
        juce.runFor(100);
        report(rig, "3b · ... y después la otra (la última), con la X", mark);
    }
    {
        HostRig rig;
        rig.windows->activate(rig.open(1));
        rig.windows->activate(rig.app); // el clic en el ojo de la Cadena activa la app
        auto mark = rig.mark();
        rig.host->close(PluginId{1}); // editor.close
        report(rig, "4 · Ojo desde la Cadena (o «Cerrar todas»): la app ya tiene el primer plano", mark);
    }
    {
        HostRig rig;
        void* first = rig.open(1);
        rig.open(2);
        rig.windows->activate(first);
        auto mark = rig.mark();
        rig.host->hide(PluginId{1}); // editor.hide por tapar PÁNICO
        report(rig, "5 · editor.hide por tapar PÁNICO con otra flotante abierta", mark);
    }
    {
        HostRig rig;
        rig.windows->activate(rig.open(1));
        rig.windows->activate(rig.folder); // el usuario volvió a la carpeta
        auto mark = rig.mark();
        rig.host->close(PluginId{1}); // editor.close desde el remoto o MIDI
        report(rig, "6 · El usuario está en la carpeta y la flotante se cierra desde el remoto", mark);
    }
    {
        HostRig rig;
        rig.windows->at(rig.app).minimised = true;
        rig.windows->activate(rig.open(1));
        auto mark = rig.mark();
        rig.instances[1]->client->onSurfaceAction(EditorAction::Close);
        juce.runFor(100);
        report(rig, "7 · La ventana principal está minimizada", mark);
    }
    {
        HostRig rig;
        rig.windows->activate(rig.open(1));
        const ScopedHandoffOption off(false); // QA (H3): se restaura al salir del ámbito
        auto mark = rig.mark();
        rig.instances[1]->client->onSurfaceAction(EditorAction::Close);
        juce.runFor(100);
        report(rig, "8 · Antes de WS-183 (cesión apagada), la X", mark);
    }
    {
        HostRig rig;
        rig.windows->activate(rig.open(1));
        rig.open(2); // AudioHost::navigate: abre el siguiente sin primer plano...
        auto mark = rig.mark();
        rig.host->hideForNavigation(PluginId{1}, PluginId{2}); // ... y oculta el actual
        report(rig, "9 · «Siguiente» de la barra gris (navegación, QA H1)", mark);
    }
    {
        HostRig rig;
        void* first = rig.open(1, EditorFrame::Native, false); // sin ownerWindow: abiertas desde el remoto
        rig.open(2, EditorFrame::Native, false);
        rig.windows->activate(first);
        auto mark = rig.mark();
        rig.instances[1]->client->onSurfaceAction(EditorAction::Close);
        juce.runFor(100);
        report(rig, "10a · Dos flotantes sin dueña (remoto, QA H2), la X de la activa", mark);
        mark = rig.mark();
        rig.instances[2]->client->onSurfaceAction(EditorAction::Close);
        juce.runFor(100);
        report(rig, "10b · ... y la última, sin principal conocida", mark);
    }
    SUCCEED();
}

//======================================================================================================================
// [.][ws183-real]: el probe con ventanas reales en dos procesos (oculto; se ejecuta a mano con el equipo libre)
//======================================================================================================================
#if defined(_WIN32)
using namespace backlinedsp::ws123;

namespace
{
void requireWindowsAllowed()
{
    if (const auto blocker = test::windowTestBlocker(); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker);
}

/// El propio ejecutable de tests como motor hijo ([.][ws123-engine-child] de Ws123RealTests.cpp) dentro de un Job con
/// KILL_ON_JOB_CLOSE: si el test muere, el motor muere con él.
struct ProbeChild
{
    explicit ProbeChild(const std::wstring& arguments)
    {
        const auto self = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
        const std::wstring exe = self.getFullPathName().toWideCharPointer();
        job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        std::wstring commandLine = L"\"" + exe + L"\" " + arguments;
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        started = CreateProcessW(exe.c_str(), commandLine.data(), nullptr, nullptr, FALSE,
                                 CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info) != 0;
        if (started)
        {
            AssignProcessToJobObject(job, info.hProcess);
            ResumeThread(info.hThread);
        }
    }

    ~ProbeChild()
    {
        if (started && WaitForSingleObject(info.hProcess, 0) == WAIT_TIMEOUT)
        {
            TerminateProcess(info.hProcess, 99);
            WaitForSingleObject(info.hProcess, 5000);
        }
        if (info.hThread != nullptr)
            CloseHandle(info.hThread);
        if (info.hProcess != nullptr)
            CloseHandle(info.hProcess);
        if (job != nullptr)
            CloseHandle(job);
    }

    ProbeChild(const ProbeChild&) = delete;
    ProbeChild& operator=(const ProbeChild&) = delete;

    HANDLE job = nullptr;
    PROCESS_INFORMATION info{};
    bool started = false;
};

/// La UI local contra el motor hijo.
struct ProbeClient
{
    Result call(const Command& command, std::vector<ServerMessage>* seen = nullptr)
    {
        const auto id = client.sendCommand(command);
        const auto deadline = Clock::now() + std::chrono::seconds(30);
        while (Clock::now() < deadline)
            if (auto message = client.receive(std::chrono::milliseconds(20)))
            {
                if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == id)
                    return *result;
                if (seen != nullptr)
                    seen->push_back(std::move(*message));
            }
        FAIL("sin result");
        return {};
    }

    json state()
    {
        std::vector<ServerMessage> seen;
        call(StateGet{}, &seen);
        for (const auto& message : seen)
            if (const auto* full = std::get_if<StateFull>(&message))
                return json::parse(full->state);
        FAIL("state.get sin state.full");
        return {};
    }

    void drain(int ms)
    {
        const auto end = Clock::now() + std::chrono::milliseconds(ms);
        while (Clock::now() < end)
            client.receive(std::chrono::milliseconds(10));
    }

    EngineClient client;
};

EditorOpen floatingAt(PluginId id, juce::Point<int> at, HWND owner)
{
    EditorOpen open;
    open.nodeId = id;
    open.placement.x = at.x;
    open.placement.y = at.y;
    open.placement.display = 0;
    open.placement.fullscreen = false;
    open.placement.frame = EditorFrame::Native; // la flotante (ojo, «Flotante»)
    open.placement.fit = EditorFit::None;
    open.focus.ownerWindow = handleValue(owner);
    return open;
}

HWND windowIn(const Result& result)
{
    return result.data.empty() ? nullptr : handleOf(json::parse(result.data).value("window", std::uint64_t{0}));
}

enum class Via : std::uint8_t
{
    X,           ///< la X del marco: WM_SYSCOMMAND/SC_CLOSE publicado a la ventana (el camino del botón)
    EditorClose, ///< editor.close con la flotante activa (remoto, MIDI)
    EditorHide   ///< editor.hide (el ocultado por tapar PÁNICO, WS-179)
};

struct ProbeCase
{
    const char* name;
    int floatings;      ///< 1 o 2
    Via via;            ///< cómo se va la flotante 1 (la activa)
    bool appLast;       ///< la última ventana activa antes de la flotante fue la app (control); si no, la carpeta
    const char* before; ///< esperado sin WS-183 («-» = sólo se registra)
    const char* after;  ///< esperado con WS-183
    bool closeSecond;   ///< después, la X de la flotante 2 (que debe tener el primer plano)
    const char* secondBefore;
    const char* secondAfter;
};
} // namespace

TEST_CASE("ws183 real: closing or hiding the active floating editor hands the foreground to the right window",
          "[.][ws183-real][real][window]")
{
    requireWindowsAllowed();
    ScopedJuceRuntime juce;
    const HWND initial = GetForegroundWindow();
    test::ForegroundWatch watch; // cada cambio de primer plano (sólo lectura); aquí se toma a propósito y se devuelve
    const auto log = [](const std::string& line) { std::cout << "[ws183-real] " << line << std::endl; };
    log("primer plano inicial " + hexOf(initial) + " (pid " + std::to_string(test::foregroundPid()) +
        "); inactividad " + fixed(test::userIdleSeconds()) + " s; ForegroundLockTimeout " +
        std::to_string(test::foregroundLockTimeoutMs()) + " ms");

    testing::DataDirGuard dataDir; // el hijo la hereda: su engine.json y su catálogo, temporales
    seedTestPluginCatalog(dataDir.path);
    const auto session = writeSession(dataDir.path, {ws056::testPluginRef(), ws056::testPluginRef()}, "ws183-real");
    const auto port = static_cast<std::uint16_t>(29930 + GetCurrentProcessId() % 20);
    const auto stopFile = dataDir.path / "ws183-child.stop";

    const auto display = virtualDisplays()[0];
    const int x0 = display.userX + 40;
    const int y0 = display.userY + 40;
    TestAppWindow::Options appOptions;
    appOptions.title = L"ws183 app (dueña)";
    appOptions.label = L"BacklineDSP · ventana principal de prueba (dueña de las flotantes)";
    appOptions.bounds = physicalOf({x0, y0, 1100, 760});
    TestAppWindow::Options folderOptions;
    folderOptions.title = L"ws183 carpeta";
    folderOptions.label = L"Carpeta del Explorador (otra aplicación)";
    folderOptions.bounds = physicalOf({x0 + 300, y0 + 80, 900, 640});
    folderOptions.color = RGB(30, 72, 110);
    requireWindowsAllowed();
    TestAppWindow app(appOptions);
    TestAppWindow folder(folderOptions);
    for (HWND own : {app.hwnd(), folder.hwnd()}) // QA (mejora): también la app y la carpeta, fuera del escritorio real
    {
        RECT rect{};
        GetWindowRect(own, &rect);
        REQUIRE(outsideRealDesktop(rect));
    }
    // QA (H4): el usuario usó el equipo (inactividad por debajo de la exigida) y ¿el primer plano es nuestro (este
    // proceso o el motor hijo)? Se mira ANTES de tomar o devolver el primer plano; si el usuario está, no se toca.
    const auto userActive = []
    {
        const double idle = test::userIdleSeconds();
        return idle >= 0.0 && idle < test::minimumIdleSeconds();
    };
    const auto foregroundIsOurs = [](DWORD childPid)
    {
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        return pid == GetCurrentProcessId() || pid == childPid;
    };
    const juce::Point<int> firstAt{x0 + 120, y0 + 140};
    const juce::Point<int> secondAt{x0 + 640, y0 + 220};

    const std::vector<ProbeCase> cases{
        {"A · una flotante, X", 1, Via::X, false, "carpeta", "app", false, "", ""},
        {"B · una flotante, editor.close", 1, Via::EditorClose, false, "carpeta", "app", false, "", ""},
        {"C · una flotante, editor.hide (PÁNICO)", 1, Via::EditorHide, false, "carpeta", "app", false, "", ""},
        {"C2 · dos flotantes, editor.hide de la activa (PÁNICO)", 2, Via::EditorHide, false, "-", "app", false, "", ""},
        {"D · dos flotantes, X de la activa y después X de la otra", 2, Via::X, false, "-", "flotante 2", true, "-",
         "app"},
        {"E · control: la app fue la última activa, X", 1, Via::X, true, "app", "app", false, "", ""},
    };

    for (const bool handoff : {false, true})
    {
        const std::string variant = handoff ? "con WS-183" : "antes de WS-183 (BACKLINEDSP_NO_FOREGROUND_HANDOFF=1)";
        std::error_code ignored;
        std::filesystem::remove(stopFile, ignored);
        // El hijo hereda el entorno; las variables se fijan sólo mientras se crea y vuelven a como estaban (QA, H3).
        const auto childProcess = [&]
        {
            const ScopedEnvVar sessionVar("WS123_CHILD_SESSION", session.string().c_str());
            const ScopedEnvVar portVar("WS123_CHILD_PORT", std::to_string(port).c_str());
            const ScopedEnvVar stopVar("WS123_CHILD_STOP", stopFile.string().c_str());
            const ScopedEnvVar delayVar("WS123_CHILD_DELAY_MS", "0");
            const ScopedEnvVar handoffVar("BACKLINEDSP_NO_FOREGROUND_HANDOFF", handoff ? nullptr : "1");
            return std::make_unique<ProbeChild>(L"\"[ws123-engine-child]\"");
        }();
        ProbeChild& child = *childProcess;
        REQUIRE(child.started);
        const DWORD childPid = child.info.dwProcessId;
        watch.addOwnPid(childPid);
        std::optional<EngineDiscoveryInfo> discovery;
        for (int i = 0; i < 400 && !discovery; ++i)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            if (auto found = readDiscoveryFile(); found && found->port == port)
                discovery = found;
        }
        REQUIRE(discovery.has_value());
        ProbeClient rig;
        EngineClient::Options clientOptions;
        clientOptions.port = port;
        clientOptions.token = discovery->token;
        clientOptions.kind = ClientKind::DesktopUi;
        clientOptions.name = "ws183-real";
        REQUIRE(rig.client.connect(clientOptions, std::chrono::seconds(10)));
        json doc;
        for (int i = 0; i < 80; ++i)
        {
            doc = rig.state();
            if (doc["plugins"]["pl1"]["instance"] == "ready" && doc["plugins"]["pl2"]["instance"] == "ready")
                break;
            rig.drain(100);
        }
        REQUIRE(doc["plugins"]["pl1"]["instance"] == "ready");
        REQUIRE(doc["plugins"]["pl2"]["instance"] == "ready");
        log(variant + ": motor hijo pid " + std::to_string(childPid));

        for (const auto& c : cases)
        {
            // Antes de cada apertura: inactividad y primer plano (el inicial, devuelto al final del caso anterior).
            requireWindowsAllowed();
            HWND editors[2] = {nullptr, nullptr};
            for (int i = 0; i < c.floatings; ++i)
            {
                const auto opened = rig.call(
                    floatingAt(PluginId{static_cast<std::uint32_t>(i + 1)}, i == 0 ? firstAt : secondAt, app.hwnd()));
                REQUIRE(opened.ok);
                editors[i] = windowIn(opened);
                REQUIRE(editors[i] != nullptr);
                REQUIRE(GetWindow(editors[i], GW_OWNER) == app.hwnd());
                RECT rect{};
                GetWindowRect(editors[i], &rect);
                REQUIRE(outsideRealDesktop(rect));
            }
            rig.drain(300);
            const auto nameOf = [&](HWND w) -> std::string
            {
                if (w == app.hwnd())
                    return "app";
                if (w == folder.hwnd())
                    return "carpeta";
                if (w == editors[0])
                    return "flotante 1";
                if (w == editors[1] && w != nullptr)
                    return "flotante 2";
                if (w == initial)
                    return "inicial";
                DWORD pid = 0;
                GetWindowThreadProcessId(w, &pid);
                return "otra (" + test::processExeName(pid) + ", pid " + std::to_string(pid) + ")";
            };
            const auto zText = [&]
            {
                std::string text = "orden Z: flotante 1 " + std::to_string(zIndex(editors[0]));
                if (editors[1] != nullptr)
                    text += ", flotante 2 " + std::to_string(zIndex(editors[1]));
                return text + ", carpeta " + std::to_string(zIndex(folder.hwnd())) + ", app " +
                       std::to_string(zIndex(app.hwnd()));
            };

            // La carpeta, entre las flotantes y la app (sin activar nada).
            bringAbove(folder, {app.hwnd()});
            // QA (H4): justo antes de tomar el primer plano, otra vez la guarda (inactividad y primer plano).
            const auto gate = test::windowTestBlocker();
            if (userActive() || !gate.empty())
            {
                for (int i = 0; i < c.floatings; ++i)
                    rig.call(EditorClose{PluginId{static_cast<std::uint32_t>(i + 1)}});
                SKIP("ventana de prueba no abierta: "
                     << (gate.empty() ? std::string(test::kWindowGuardMarker) + " el usuario usa el equipo" : gate)
                     << " (no se toma el primer plano)");
            }
            const auto takenAt = Clock::now();
            // Como el usuario: la última ventana activa antes de la flotante (la carpeta o, en el control, la app).
            TestAppWindow& last = c.appLast ? app : folder;
            last.run([](HWND w) { SetForegroundWindow(w); });
            if (GetForegroundWindow() != last.hwnd())
            {
                for (int i = 0; i < c.floatings; ++i)
                    rig.call(EditorClose{PluginId{static_cast<std::uint32_t>(i + 1)}});
                SKIP("este proceso no puede tomar el primer plano: ejecútalo desde una consola en primer plano");
            }
            // Después, el usuario pasa a la flotante 1: el cliente pide el primer plano para ella (bringToFront).
            AllowSetForegroundWindow(childPid);
            EditorShow show;
            show.nodeId = PluginId{1};
            show.focus.bringToFront = true;
            show.focus.clientPid = static_cast<std::int64_t>(GetCurrentProcessId());
            CHECK(rig.call(show).ok);
            for (int i = 0; i < 30 && GetForegroundWindow() != editors[0]; ++i)
                rig.drain(10);
            const bool active = GetForegroundWindow() == editors[0];
            CHECK(active);
            if (c.floatings == 2) // la otra flotante también a la vista, por encima de la carpeta
                moveJustAbove(editors[1], {folder.hwnd()});
            const auto zBefore = zText();

            switch (c.via)
            {
            case Via::X:
                PostMessageW(editors[0], WM_SYSCOMMAND, SC_CLOSE, 0);
                break;
            case Via::EditorClose:
                CHECK(rig.call(EditorClose{PluginId{1}}).ok);
                break;
            case Via::EditorHide:
                CHECK(rig.call(EditorHide{PluginId{1}}).ok);
                break;
            }
            rig.drain(400);
            const auto got = nameOf(GetForegroundWindow());
            const std::string expected = handoff ? c.after : c.before;
            log(variant + " | " + c.name + " | flotante activa " + (active ? "sí" : "NO") + "; " + zBefore +
                " | primer plano después: " + got + " (esperado " + expected + ")");
            if (expected != "-")
                CHECK(got == expected);

            if (c.closeSecond)
            {
                const bool secondActive = GetForegroundWindow() == editors[1];
                PostMessageW(editors[1], WM_SYSCOMMAND, SC_CLOSE, 0);
                rig.drain(400);
                const auto gotSecond = nameOf(GetForegroundWindow());
                const std::string expectedSecond = handoff ? c.secondAfter : c.secondBefore;
                log(variant + " | " + c.name + " (la segunda) | flotante 2 activa " + (secondActive ? "sí" : "no") +
                    " | primer plano después: " + gotSecond + " (esperado " + expectedSecond + ")");
                if (expectedSecond != "-")
                    CHECK(gotSecond == expectedSecond);
            }

            // Limpieza y devolución del primer plano a la ventana inicial (el proceso del test lo tiene ahora si quedó
            // en la app o en la carpeta).
            for (int i = 0; i < c.floatings; ++i)
                rig.call(EditorClose{PluginId{static_cast<std::uint32_t>(i + 1)}});
            rig.drain(200);
            // QA (H4): antes de devolverlo, ¿sigue libre el equipo y el primer plano es nuestro? Si el usuario empezó a
            // usarlo, o el primer plano ya es de otra aplicación, no se toca y se para aquí.
            const bool userNow = userActive();
            const bool ours = foregroundIsOurs(childPid);
            if (!userNow && ours && GetForegroundWindow() != initial && IsWindow(initial) != 0)
                SetForegroundWindow(initial);
            const double heldMs = msBetween(takenAt, Clock::now());
            const bool restored = GetForegroundWindow() == initial;
            log(variant + " | " + c.name + " | primer plano devuelto a la ventana inicial " + (restored ? "sí" : "NO") +
                " tras " + fixed(heldMs) + " ms" + (userNow ? " (el usuario usó el equipo: no se tocó)" : "") +
                (!ours && !restored ? " (el primer plano ya no era nuestro: no se tocó)" : ""));
            if (userNow)
                SKIP(std::string(test::kWindowGuardMarker) +
                     " el usuario usó el equipo durante el probe: no se devuelve el primer plano y se para aquí");
            CHECK(restored);
            CHECK(heldMs < 2000.0);
        }
        std::ofstream(stopFile) << "fin";
        WaitForSingleObject(child.info.hProcess, 10000);
        rig.client.close();
    }
    watch.stop();
    log(watch.report());
    CHECK(GetForegroundWindow() == initial);
}
#endif
