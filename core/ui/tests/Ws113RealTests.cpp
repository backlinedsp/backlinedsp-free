// WS-113: panel de edición v3 contra el motor real en proceso (audio simulado). El motor crea de verdad las ventanas de
// editor: se abren en las pantallas virtuales del host de editores (WS-068, a la derecha de todas las reales), nunca
// dentro del escritorio, sin pedir el primer plano y sólo tras comprobar el primer plano por pid y la inactividad del
// usuario ANTES DE CADA APERTURA (WindowTestGate.h); si no se puede, SKIP con el motivo. Sin entrada simulada. Nombres
// de TEST_CASE sólo ASCII (ctest en Windows).
//
// Dos casos con el mismo recorrido (carátula en el hueco, cambio de pestaña, ventana flotante que persiste tras Atrás):
//   - con los plugins de prueba (ProbeEditor): siempre que se pueda abrir una ventana;
//   - con plugins VST3 reales (TDR Nova y Valhalla Supermassive; WS-255: sólo gratuitos): sólo con WS_PLUGIN_TESTS=1.
// Las líneas que empiezan por "[06]" son las mediciones de WS-113. Con
// WS_113_OUT=<carpeta> cada estado se guarda como PNG (la captura de la propia app con la ventana del motor compuesta
// en el hueco).

#include "CaptureCompose.h"
#include "Ws032bSupport.h"

#include "backlinedsp/ui/EditorWindowSync.h"
#include "backlinedsp/ui/FloatingEditors.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <random>
#include <sstream>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws032b;
using json = nlohmann::json;
using backlinedsp::ws131::captureCompose;
using backlinedsp::ws131::captureLogical;

namespace
{
struct SpySync final : EditorWindowSync
{
    bool placeBelow(std::int64_t editorWindow, void* app) override
    {
        calls.push_back(editorWindow);
        return native->placeBelow(editorWindow, app); // el orden Z de verdad
    }
    std::shared_ptr<EditorWindowSync> native = EditorWindowSync::createNative();
    std::vector<std::int64_t> calls;
};

std::string envText(const char* name, const std::string& fallback = {})
{
    const auto value = getEnv(name);
    return value.empty() ? fallback : value;
}

json editorNode(EditorRig& rig, PluginId id)
{
    const auto raw = rig.rawState();
    if (!raw.contains("editors") || !raw["editors"].contains(toString(id)))
        return nullptr;
    return raw["editors"][toString(id)];
}

juce::Rectangle<int> boundsOf(const json& node)
{
    return {node["bounds"]["x"].get<int>(), node["bounds"]["y"].get<int>(), node["bounds"]["width"].get<int>(),
            node["bounds"]["height"].get<int>()};
}

void savePng(const juce::Image& image, const fs::path& file)
{
    if (!image.isValid())
        return;
    const juce::File out(juce::String(file.wstring().c_str()));
    out.getParentDirectory().createDirectory();
    out.deleteFile();
    juce::FileOutputStream stream(out);
    juce::PNGImageFormat png;
    if (stream.openedOk())
        png.writeImageToStream(image, stream);
}

/// Estado a PNG: la app (fuera del escritorio) con la ventana del motor compuesta en su sitio. En el hueco, la ventana
/// del editor va dentro de `bodyBounds()`; una flotante se pone a la derecha, con su marco.
struct Shots
{
    explicit Shots(fs::path dir) : dir_(std::move(dir))
    {
    }
    [[nodiscard]] bool enabled() const
    {
        return !dir_.empty();
    }
    void take(EditorRig& rig, PluginScreen& screen, const std::string& name, std::int64_t embedded,
              std::int64_t floating = 0) const
    {
        if (!enabled())
            return;
        auto app = screen.createComponentSnapshot(screen.getLocalBounds(), true, 1.0f);
        const auto body = screen.bodyBounds();
        const auto canvas =
            captureCompose(app, captureLogical(embedded), body.getPosition(), body, captureLogical(floating));
        savePng(canvas, dir_ / (name + ".png"));
    }

private:
    fs::path dir_;
};

/// La pestaña del plugin (la cadena del canal del rig lleva otros plugins delante). -1 si no hay.
int tabOf(PluginScreen& screen, PluginId id)
{
    const auto& tabs = screen.tabsBar().model().tabs;
    for (std::size_t i = 0; i < tabs.size(); ++i)
        if (tabs[i].plugin == id)
            return static_cast<int>(i);
    return -1;
}

std::int64_t windowOf(EditorRig& rig, PluginId id)
{
    return rig.source.pluginDetail(id).editorWindow;
}

/// Aserción previa de la ventana flotante (nunca sobre el escritorio real) y guarda de primer plano e inactividad.
#define WS113_BEFORE_FLOAT(floats_, id_)                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        const auto hazard_ = ::backlinedsp::ws032b::placementHazard((floats_).placementFor(id_));                      \
        INFO("colocacion insegura, no se abre: " << hazard_);                                                          \
        REQUIRE(hazard_.empty());                                                                                      \
        if (const auto blocker_ = ::backlinedsp::ws032b::windowBlocker(); !blocker_.empty())                           \
            SKIP("ventana de prueba no abierta: " << blocker_);                                                        \
    } while (false)

/// El recorrido completo: carátula en el hueco, cambio de pestaña (con tiempos), flotante que persiste tras Atrás.
/// `strictBounds`: el editor es redimensionable y la ventana tiene que ser el hueco (±1 px); si no, sólo cabe en él.
void runFlow(EditorRig& rig, PluginId first, PluginId second, const std::string& tag, bool strictBounds)
{
    auto& screen = rig.makeScreen(first, EditorRig::offscreenOrigin());
    auto spy = std::make_shared<SpySync>();
    screen.setWindowSync(spy);

    // Las flotantes caen en la pantalla virtual 0 del motor, nunca en el escritorio real
    const auto virtualDisplay = makeVirtualDisplays()[0];
    FloatingEditors floats(rig.source);
    floats.setAreasOverride(
        {{virtualDisplay.userX, virtualDisplay.userY, virtualDisplay.userWidth, virtualDisplay.userHeight}});
    floats.setDisplayOverride(0);
    floats.setForegroundRequests(false);
    UiPrefs prefs; // en memoria
    floats.setUiPrefs(&prefs);
    floats.onChanged = [&] { screen.floatingChanged(); };
    screen.setFloatingEditors(&floats);
    rig.source.setListener(
        [&](const RackChange&)
        {
            screen.refresh();
            floats.refresh();
        });
    const Shots shots(envText("WS_113_OUT").empty() ? fs::path{} : fs::path(envText("WS_113_OUT")));

    // ---- (a) editor.open sin marco sobre el hueco: ventana = hueco, y la app justo debajo en el orden Z
    WS032B_BEFORE_OPEN(screen);
    const auto sent = screen.editorPlacement();
    REQUIRE(sent.frame == EditorFrame::None);
    REQUIRE_FALSE(sent.fullscreen);
    screen.setAutoOpenAllowed(true); // tras la guarda
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Visible; },
                        std::chrono::seconds(30)));
    auto node = editorNode(rig, first);
    REQUIRE(node.is_object());
    CHECK(node["visibility"] == "visible");
    CHECK(node["frame"] == "none");
    const auto applied = boundsOf(node);
    const juce::Rectangle<int> hueco(sent.x, sent.y, sent.width, sent.height);
    std::cout << "[04] ws113 " << tag << " hueco: pedido (" << sent.x << "," << sent.y << " " << sent.width << "x"
              << sent.height << "); aplicado (" << applied.getX() << "," << applied.getY() << " " << applied.getWidth()
              << "x" << applied.getHeight() << ") escala " << node.value("scale", 1.0) << " recorte "
              << node.value("clipped", false) << " por " << node.value("fitBy", std::string("?")) << std::endl;
    if (strictBounds)
    {
        CHECK(std::abs(applied.getX() - hueco.getX()) <= 1);
        CHECK(std::abs(applied.getY() - hueco.getY()) <= 1);
        CHECK(std::abs(applied.getWidth() - hueco.getWidth()) <= 1);
        CHECK(std::abs(applied.getHeight() - hueco.getHeight()) <= 1);
    }
    else
    {
        CHECK(applied.getWidth() <= hueco.getWidth() + 1); // nunca fuera del hueco
        CHECK(applied.getHeight() <= hueco.getHeight() + 1);
        CHECK(applied.getX() >= hueco.getX() - 1);
        CHECK(applied.getY() >= hueco.getY() - 1);
    }
    CHECK(screen.state().editorWindow.frame == "none");
#if defined(_WIN32)
    REQUIRE(rig.waitFor([&] { return windowOf(rig, first) != 0; }));
    CHECK(screen.state().editorHandle == windowOf(rig, first));
    REQUIRE(rig.waitFor([&] { return !spy->calls.empty(); }));
    CHECK(spy->calls.front() == windowOf(rig, first)); // la app queda justo debajo del editor
    const auto* open = rig.outcomeOf("editor.open");
    REQUIRE(open != nullptr);
    CHECK(open->data.find("\"foreground\":false") != std::string::npos);
#endif
#if defined(_WIN32)
    // Orden Z real: la app (ventana temporal, sin activar, fuera del escritorio) queda justo debajo del editor
    rig.root->setVisible(true);
    rig.root->addToDesktop(juce::ComponentPeer::windowIsTemporary);
    REQUIRE(screen.getPeer() != nullptr);
    const auto checkZ = [&](PluginId id, const char* when)
    {
        REQUIRE(rig.waitFor([&] { return windowOf(rig, id) != 0; }));
        REQUIRE(screen.syncZOrder());
        auto* app = static_cast<HWND>(screen.getPeer()->getNativeHandle());
        auto* editorWindow = reinterpret_cast<HWND>(static_cast<std::intptr_t>(windowOf(rig, id)));
        const bool directlyAbove = ::GetWindow(app, GW_HWNDPREV) == editorWindow;
        bool editorAbove = false;
        for (auto* w = ::GetWindow(app, GW_HWNDPREV); w != nullptr; w = ::GetWindow(w, GW_HWNDPREV))
            editorAbove = editorAbove || w == editorWindow;
        std::cout << "[04] ws113 " << tag << " orden Z (" << when << ", plugin " << toString(id) << "): editor "
                  << editorWindow << " directamente encima de la app " << app << ": " << (directlyAbove ? "si" : "no")
                  << "; encima en la pila: " << (editorAbove ? "si" : "no") << std::endl;
        CHECK(editorAbove);
        CHECK(directlyAbove);
    };
    checkZ(first, "al entrar");
#else
    const auto checkZ = [](PluginId, const char*) {};
#endif
    rig.settle(1500); // primer pintado del editor
    shots.take(rig, screen, "08-01-caratula-" + tag, rig.editorWindowNow(first, "08-01"));

    // ---- (b) cambiar de pestaña: el primero oculto, el segundo visible, sin editor.close; con tiempos
    REQUIRE(tabOf(screen, first) >= 0);
    REQUIRE(tabOf(screen, second) >= 0);
    std::vector<double> millis;
    for (int round = 0; round < 3; ++round)
    {
        const bool toSecond = round % 2 == 0;
        const auto from = toSecond ? first : second;
        const auto to = toSecond ? second : first;
        WS032B_BEFORE_OPEN(screen); // antes de cada apertura, también al cambiar de pestaña
        const auto start = std::chrono::steady_clock::now();
        screen.tabsBar().tab(tabOf(screen, to))->activate();
        REQUIRE(rig.waitFor(
            [&]
            {
                return rig.source.pluginDetail(from).editor == EditorStatus::Hidden &&
                       rig.source.pluginDetail(to).editor == EditorStatus::Visible;
            },
            std::chrono::seconds(30)));
        millis.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        CHECK(screen.plugin() == to);
        CHECK(rig.outcomeOf("editor.close") == nullptr); // ocultar conserva la memoria del editor
        CHECK(editorNode(rig, from)["visibility"] == "hidden");
        CHECK(editorNode(rig, to)["visibility"] == "visible");
        CHECK(editorNode(rig, to)["frame"] == "none");
        checkZ(to, toSecond ? "tras cambiar a la pestana 2" : "tras volver a la pestana 1");
        std::cout << "[06] ws113 " << tag << " cambio de pestana " << (round + 1) << " ("
                  << (toSecond ? "1->2" : "2->1") << "): " << std::fixed << std::setprecision(1) << millis.back()
                  << " ms hasta editor visible" << std::endl;
        if (round == 0)
        {
            rig.settle(1500);
            shots.take(rig, screen, "08-02-pestana-2-" + tag, rig.editorWindowNow(second, "08-02"));
        }
    }
    {
        const double sum = std::accumulate(millis.begin(), millis.end(), 0.0);
        std::cout << "[06] ws113 " << tag << " cambio de pestana: " << millis.size() << " cambios, media " << std::fixed
                  << std::setprecision(1) << sum / static_cast<double>(millis.size()) << " ms, maximo "
                  << *std::max_element(millis.begin(), millis.end()) << " ms" << std::endl;
    }
    REQUIRE(screen.plugin() == second); // 3 cambios: 1->2, 2->1, 1->2
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(second).editor == EditorStatus::Visible; }));

    // ---- (c) flotante: ventana con marco nativo a tamaño natural, que sigue viva tras Atrás
    WS113_BEFORE_FLOAT(floats, second);
    screen.floatButton().onClick();
    REQUIRE(rig.waitFor(
        [&]
        {
            const auto n = editorNode(rig, second);
            return n.is_object() && n["frame"] == "native" && n["visibility"] == "visible";
        },
        std::chrono::seconds(30)));
    node = editorNode(rig, second);
    CHECK_FALSE(node["fullscreen"].get<bool>());
    const auto natural = boundsOf(node);
    CHECK(natural.getWidth() > 0);
    CHECK(natural.getHeight() > 0);
    CHECK(juce::Rectangle<int>(natural)
              .getIntersection(juce::Desktop::getInstance().getDisplays().getTotalBounds(false))
              .isEmpty()); // virtual, no el escritorio
    CHECK(floats.contains(second));
    CHECK(screen.floatingNow());
    CHECK_FALSE(screen.showsEditorMarker()); // ya no es el editor del hueco
    CHECK(screen.dockBackButton().isVisible());
    CHECK(screen.tabsBar().tab(tabOf(screen, second))->floating());
    std::cout << "[04] ws113 " << tag << " flotante: marco " << node["frame"] << ", " << natural.getWidth() << "x"
              << natural.getHeight() << " en (" << natural.getX() << "," << natural.getY() << "), escala "
              << node.value("scale", 1.0) << std::endl;
    rig.settle(1500);
    shots.take(rig, screen, "08-03-flotante-" + tag, 0, rig.editorWindowNow(second, "08-03"));

    screen.backButton().onClick(); // Atrás: vuelve al Rack; la flotante persiste
    screen.setVisible(false);      // lo que hace RackView: el panel se oculta al volver
    rig.settle(1500);
    CHECK(rig.closed == 1);
    node = editorNode(rig, second);
    REQUIRE(node.is_object());
    CHECK(node["visibility"] == "visible"); // sigue viva
    CHECK(node["frame"] == "native");
    CHECK(floats.contains(second));
    CHECK(rig.outcomeOf("editor.close") != nullptr); // sólo el de cambiar de marco al hacerla flotante
    CHECK(editorNode(rig, first)["visibility"] == "hidden");
    {
        // El Rack tras «Atrás»: la tarjeta lleva el indicador de ventana abierta y la flotante sigue viva
        rig.root->removeFromDesktop();
        screen.setVisible(false);
        RackViewOptions options;
        options.animate = false;
        RackView rack(rig.source, options);
        rack.setSize(1280, 800);
        rack.floatingEditors().setAreasOverride(
            {{virtualDisplay.userX, virtualDisplay.userY, virtualDisplay.userWidth, virtualDisplay.userHeight}});
        rack.floatingEditors().setDisplayOverride(0);
        rack.floatingEditors().setForegroundRequests(false);
        WS113_BEFORE_FLOAT(rack.floatingEditors(), second);
        CHECK(rack.floatingEditors().open(second, false) == FloatingEditors::OpenResult::Opened);
        rig.settle(500);
        PluginCardView* card = nullptr;
        for (int i = 0; i < rack.columnCount() && card == nullptr; ++i)
            card = rack.column(i)->cards().cardFor(second);
        REQUIRE(card != nullptr);
        CHECK(card->model().floating);
        CHECK(editorNode(rig, second)["visibility"] == "visible");
        if (shots.enabled())
        {
            auto app = rack.createComponentSnapshot(rack.getLocalBounds(), true, 1.0f);
            const auto canvas = captureCompose(app, {}, {}, {}, captureLogical(rig.editorWindowNow(second, "08-04")));
            savePng(canvas, fs::path(envText("WS_113_OUT")) / ("08-04-atras-con-flotante-" + tag + ".png"));
        }
        rack.floatingEditors().closeAll();
        rig.source.setListener({});
    }

    // ---- Limpieza: nada de ventanas vivas al terminar
    CHECK(floats.closeAll() <= 1);
    REQUIRE(rig.source.closeEditor(first) == CommandResult::Ok);
    const bool clean = rig.waitFor([&] { return rig.rawState()["editors"].empty(); }, std::chrono::seconds(30));
    INFO("editores que siguen vivos: " << rig.rawState()["editors"].dump());
    REQUIRE(clean);
}

bool realPluginTestsEnabled()
{
    return envText("WS_PLUGIN_TESTS") == "1";
}
} // namespace

TEST_CASE("ws113 real: la caratula en el hueco, el cambio de pestana sin close y la flotante que persiste",
          "[ws113][real][window]")
{
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    EditorRig rig;
    const auto first = rig.addPlugin(kEditorPlugin);
    const auto second = rig.addPlugin(kSecondEditorPlugin);
    REQUIRE(first.value != 0);
    REQUIRE(second.value != 0);
    runFlow(rig, first, second, "probe", true);
}

TEST_CASE("ws113 real plugins: TDR Nova y Supermassive en el hueco, con pestanas y como ventana flotante",
          "[ws113][real][window][plugins]")
{
    if (!realPluginTestsEnabled())
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    namespace fsx = std::filesystem;
    const fsx::path source = envText("WS_PLUGIN_TESTS_VST3_DIR", "C:/Program Files/Common Files/VST3");
    const auto names = test::real_plugins::allowedVst3(); // WS-255: TDR Nova y Supermassive (antes Pro-Q 4, en trial)
    // Una carpeta propia con copias de los dos .vst3: el escaner real no recorre las otras decenas de plugins
    const auto dir = fsx::temp_directory_path() / ("ws113-vst3-" + std::to_string(std::random_device{}()));
    fsx::create_directories(dir);
    struct Cleanup
    {
        fsx::path path;
        ~Cleanup()
        {
            std::error_code ignored;
            fsx::remove_all(path, ignored);
        }
    } cleanup{dir};
    if (const auto why = copyAllowedRealVst3(source, names, dir); !why.empty()) // WS-255
        SKIP(why);
    EditorRig rig(dir);
    REQUIRE(rig.scan());
    const auto find = [&](const std::string& token)
    {
        const auto& catalog = rig.source.catalog();
        const auto it = std::find_if(catalog.begin(), catalog.end(), [&](const PluginDescription& d)
                                     { return d.ref.name.find(token) != std::string::npos; });
        REQUIRE(it != catalog.end());
        return it->ref.name;
    };
    const auto firstName = find("Nova");
    const auto secondName = find("Supermassive");
    // Supermassive sólo acepta estéreo (como Pro-Q 4): los dos van al canal Bus (estéreo) del rig
    const auto first = rig.addPlugin(firstName, 5);
    const auto second = rig.addPlugin(secondName, 5);
    REQUIRE(first.value != 0);
    REQUIRE(second.value != 0);
    REQUIRE(rig.source.pluginDetail(first).hasEditor);
    REQUIRE(rig.source.pluginDetail(second).hasEditor);
    runFlow(rig, first, second, "real", false);
}
