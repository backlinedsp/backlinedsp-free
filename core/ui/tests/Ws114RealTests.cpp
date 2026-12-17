// WS-114 (b): navegación por modos de la app COMPLETA (AppShell sobre ProtocolRackSource) contra el motor real en
// proceso (audio simulado) con un plugin con editor nativo. Recorre Rack -> Cadena -> Cues -> Directo por tecla, abre
// el panel del plugin desde la Cadena (el motor crea de verdad la ventana del editor, en las pantallas virtuales del
// host de editores, WS-068, a la derecha de todas las reales, nunca dentro del escritorio, sin pedir el primer plano y
// sólo tras comprobar el primer plano por pid y la inactividad del usuario ANTES DE CADA APERTURA; si no se puede, SKIP
// con el motivo), vuelve con Esc a la Cadena, cambia de modo con el panel abierto (editor.hide, nunca editor.close) y
// repite el recorrido con SHOW activo: todos los modos accesibles y el contenido bloqueado por el motor. Sin entrada
// simulada: las pulsaciones se construyen con juce::KeyPress en código y pasan por AppShell::keyPressed.
//
// Dos casos con el mismo recorrido:
//   - con los plugins de prueba (ProbeEditor): siempre que se pueda abrir una ventana;
//   - con plugins VST3 reales (TDR Nova y Valhalla Supermassive; WS-255: sólo gratuitos): sólo con WS_PLUGIN_TESTS=1.
// Con WS_114_OUT=<carpeta> cada estado se guarda como PNG (la captura de la propia app con la ventana del motor
// compuesta en el hueco del panel). Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "CaptureCompose.h"
#include "Ws032bSupport.h"

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/KeyBridge.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <random>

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
std::string envText(const char* name, const std::string& fallback = {})
{
    const auto value = getEnv(name);
    return value.empty() ? fallback : value;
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

std::int64_t windowOf(EditorRig& rig, PluginId id)
{
    return rig.source.pluginDetail(id).editorWindow;
}

int outcomesOf(EditorRig& rig, const std::string& type)
{
    int n = 0;
    for (const auto& o : rig.outcomes)
        n += o.type == type ? 1 : 0;
    return n;
}

/// La barrera real: un comando del protocolo mandado por un cliente propio (no por la UI, que ya lo filtra) y la
/// respuesta del motor.
std::optional<Result> sendRaw(EditorRig& rig, const Command& command)
{
    (void)rig.rawState(); // conecta el cliente propio
    const auto id = rig.client.sendCommand(command);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (std::chrono::steady_clock::now() < deadline)
    {
        rig.pumpOnce();
        while (auto message = rig.client.receive(std::chrono::milliseconds(0)))
            if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == id)
                return *result;
    }
    return std::nullopt;
}

ChannelId channelOf(EditorRig& rig, PluginId id)
{
    for (const auto& c : rig.source.state().channels)
        for (const auto& s : c.slots)
            if (s.id == id)
                return c.id;
    return {};
}

/// La app completa (fuera del escritorio) y sus capturas, con la ventana del editor del motor compuesta en el hueco.
struct App
{
    App(EditorRig& rigIn, fs::path outDir) : rig(rigIn), out(std::move(outDir))
    {
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(rig.source, o);
        shell->setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
        shell->setTextFocusProbe([] { return false; });
        shell->rack().setPluginLibrary(&rig.source, {}); // la biblioteca real del motor, sólo en memoria
        root.addAndMakeVisible(*shell);
        const auto origin = EditorRig::offscreenOrigin();
        root.setBounds(origin.x, origin.y, 1366, 768);
        shell->setBounds(0, 0, 1366, 768);
        // El panel del plugin nace sin apertura automática, en la pantalla virtual 0 y sin pedir el primer plano: la
        // apertura sólo se permite tras la guarda de primer plano e inactividad, antes de cada apertura.
        shell->rack().onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(false);
        };
        tick();
    }
    ~App()
    {
        shell.reset();
    }
    void tick()
    {
        shell->refresh(juce::Time::getMillisecondCounter());
    }
    void settle(int ms)
    {
        rig.settle(ms);
        tick();
    }
    RackView& rack()
    {
        return shell->rack();
    }
    bool key(Key k, bool primary = false)
    {
        const bool used = shell->keyPressed(keyPressFromChord(KeyChord{k, primary, false, false}));
        rig.settle(60);
        tick();
        return used;
    }
    bool digit(int n)
    {
        return key(digitKey(n));
    }
    /// Abre el editor del panel que ya está en pantalla, tras la guarda de seguridad. SKIP si no se puede ahora.
    void openGuarded(PluginId plugin, const char* what)
    {
        auto* screen = rack().pluginScreen();
        REQUIRE(screen != nullptr);
        REQUIRE(rack().pluginScreenVisible());
        WS032B_BEFORE_OPEN(*screen);
        screen->setAutoOpenAllowed(true); // tras la guarda
        const bool opened = rig.waitFor([&] { return rig.source.pluginDetail(plugin).editor == EditorStatus::Visible; },
                                        std::chrono::seconds(30));
        screen->setAutoOpenAllowed(false); // la siguiente apertura vuelve a pasar la guarda
        INFO(what);
        REQUIRE(opened);
        settle(1500); // primer pintado del editor
    }
    /// PNG del estado: la app con la ventana del editor compuesta en el hueco del panel si está a la vista.
    void shot(const std::string& name, PluginId editorOf = {})
    {
        if (out.empty())
            return;
        tick();
        auto app = shell->createComponentSnapshot(shell->getLocalBounds(), true, 1.0f);
        if (editorOf.isValid() && rack().pluginScreenVisible() && rack().pluginScreen() != nullptr)
        {
            const auto inside = captureLogical(rig.editorWindowNow(editorOf, name));
            if (inside.isValid())
            {
                auto* screen = rack().pluginScreen();
                const auto body = screen->bodyBounds();
                const auto origin = shell->getLocalPoint(screen, body.getPosition());
                app = captureCompose(app, inside, origin, body.withPosition(origin));
            }
        }
        savePng(app, out / (name + ".png"));
    }
    EditorRig& rig;
    fs::path out;
    juce::Component root;
    std::unique_ptr<AppShell> shell;
};

/// El recorrido completo con el motor real. `first` y `second` son plugins con editor nativo.
void runFlow(EditorRig& rig, PluginId first, PluginId second, const std::string& tag)
{
    const fs::path outDir = envText("WS_114_OUT").empty() ? fs::path{} : fs::path(envText("WS_114_OUT"));
    App app(rig, outDir);
    auto& rack = app.rack();
    auto& bar = rack.modeBar();
    const auto channel = channelOf(rig, first);
    REQUIRE(channel.isValid());
    (void)second;

    // ---- (1) Rack, y Rack -> Cadena -> Cues -> Directo por tecla
    app.settle(300);
    CHECK(rack.currentMode() == Mode::Rack);
    CHECK(bar.modeButton(Mode::Rack).isToggled());
    CHECK(bar.getY() == rack.topBar().getBottom());
    app.shot("08-01-rack-" + tag);

    REQUIRE(app.digit(2)); // Cadena
    CHECK(rack.chainVisible());
    CHECK(rack.currentMode() == Mode::Chain);
    CHECK(bar.modeButton(Mode::Chain).isToggled());
    app.shot("08-02-cadena-" + tag);

    REQUIRE(app.digit(3)); // Cues
    CHECK(rack.snapshotsVisible());
    CHECK(rack.currentMode() == Mode::Cues);
    CHECK(bar.modeButton(Mode::Cues).isToggled());
    app.shot("08-03-cues-" + tag);

    REQUIRE_FALSE(app.digit(6)); // WS-227: la 6 ya no hace nada (no hay Directo): sigue la vista de Cues
    CHECK(rack.currentMode() == Mode::Cues);
    CHECK(rack.snapshotsVisible());

    REQUIRE(app.digit(4)); // Canales (WS-114 c): lista y ficha
    CHECK(rack.channelsVisible());
    CHECK(rack.currentMode() == Mode::Channels);
    CHECK(bar.modeButton(Mode::Channels).isToggled());
    app.shot("08-05-canales-" + tag);
    REQUIRE(app.digit(1)); // la 1 vuelve al Rack (WS-227: ya no hay Directo que alternar con la 6)
    CHECK(rack.currentMode() == Mode::Rack);

    // ---- (2) Panel del plugin desde la Cadena y Esc de vuelta a la Cadena
    REQUIRE(app.digit(2));
    rack.showChain(true, channel);
    REQUIRE(rack.chainVisible());
    rack.openPluginFromChain(first);
    REQUIRE(rack.pluginScreenVisible());
    CHECK(rack.nav().mode == Mode::Chain);
    CHECK(rack.nav().layer == Layer::Plugin);
    CHECK(bar.modeButton(Mode::Chain).isToggled()); // la franja sigue visible con el origen resaltado
    CHECK(bar.isVisible());
    CHECK(rack.pluginScreen()->getY() >= bar.getBottom());
    app.openGuarded(first, "panel desde la Cadena");
    CHECK(rig.source.pluginDetail(first).editor == EditorStatus::Visible);
    app.shot("08-06-panel-desde-cadena-" + tag, first);

    const int closesBefore = outcomesOf(rig, "editor.close");
    REQUIRE(rack.pluginScreen()->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey))); // Esc
    app.settle(300);
    CHECK_FALSE(rack.pluginScreenVisible());
    CHECK(rack.chainVisible()); // WS-044 b: Atrás vuelve a la Cadena
    CHECK(rack.currentMode() == Mode::Chain);
    CHECK(rack.nav().layer == Layer::None);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Hidden; },
                        std::chrono::seconds(30)));
    CHECK(outcomesOf(rig, "editor.close") == closesBefore); // oculta con editor.hide, nunca con close
    CHECK(editorNode(rig, first)["visibility"] == "hidden");
    app.shot("08-07-esc-vuelve-a-cadena-" + tag);

    // ---- (2b) CA-b6: el cajón de la biblioteca desde la Cadena es una capa sobre la Cadena (que sigue a la vista)
    rack.showChain(true, channel);
    rack.requestAddPluginFromChain(channel);
    REQUIRE(rack.pluginsVisible());
    CHECK(rack.chainShown());
    CHECK_FALSE(rack.rackVisible());
    CHECK(rack.nav().mode == Mode::Chain);
    CHECK(rack.nav().layer == Layer::Library);
    CHECK(bar.modeButton(Mode::Chain).isToggled());
    app.settle(300);
    app.shot("08-08-cajon-sobre-cadena-" + tag);
    rack.pluginsView()->onClose();
    app.settle(200);
    CHECK(rack.chainVisible());
    CHECK(rack.nav().layer == Layer::None);

    // ---- (2c) CA-b7: Ajustes sobre el panel: el editor se oculta, sobrevive a un cambio de densidad y vuelve en el
    // hueco nuevo
    rack.openPluginFromChain(first);
    REQUIRE(rack.pluginScreenVisible());
    app.openGuarded(first, "panel para Ajustes");
    app.shot("08-09-panel-antes-de-ajustes-" + tag, first);
    const auto gapBefore = rack.pluginScreen()->editorPlacement();
    REQUIRE(app.key(Key::Comma, true)); // Ctrl+,
    REQUIRE(app.shell->settingsVisible());
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Hidden; },
                        std::chrono::seconds(30)));
    CHECK(outcomesOf(rig, "editor.close") == closesBefore); // editor.hide, nunca close
    app.settle(300);
    app.shot("08-10-ajustes-sobre-panel-editor-oculto-" + tag);
    app.shell->openSettings(SettingsSection::Appearance);
    app.settle(200);
    REQUIRE(app.shell->settings().densityButton(Density::Touch) != nullptr);
    app.shell->settings().densityButton(Density::Touch)->onClick(); // Tactil con Ajustes abierta
    app.settle(300);
    CHECK(app.shell->appearance().density == Density::Touch);
    CHECK(rig.source.pluginDetail(first).editor == EditorStatus::Hidden); // sigue oculto mientras Ajustes esté abierta
    {
        auto& screen = *rack.pluginScreen();
        WS032B_BEFORE_OPEN(screen); // guarda antes de que el editor vuelva a aparecer
    }
    // Medida del ajuste tras la restauración (WS-126): estado del motor y ventana real a 0, 300 y 1000 ms de cerrar
    // Ajustes
    const auto t0 = std::chrono::steady_clock::now();
    const auto sample = [&](const char* when)
    {
        const auto n = editorNode(rig, first);
        std::string win = "sin ventana";
#if defined(_WIN32)
        RECT r{};
        auto* hwnd = reinterpret_cast<HWND>(static_cast<std::intptr_t>(windowOf(rig, first)));
        if (hwnd != nullptr && IsWindow(hwnd) && GetWindowRect(hwnd, &r))
        {
            win = "GetWindowRect (" + std::to_string(r.left) + "," + std::to_string(r.top) + " " +
                  std::to_string(r.right - r.left) + "x" + std::to_string(r.bottom - r.top) + ")";
            if (auto* child = GetWindow(hwnd, GW_CHILD))
            {
                RECT c{};
                GetWindowRect(child, &c);
                win += ", GW_CHILD (" + std::to_string(c.right - c.left) + "x" + std::to_string(c.bottom - c.top) + ")";
            }
        }
        LASTINPUTINFO li{sizeof(li)};
        GetLastInputInfo(&li);
        const auto idleMs = static_cast<long long>(GetTickCount() - li.dwTime);
#else
        const long long idleMs = -1;
#endif
        std::cout << "[08] ws114 " << tag << " tras cerrar Ajustes a " << when << ": motor "
                  << (n.is_object() ? n.dump() : std::string("sin editor")) << "; " << win
                  << "; inactividad del usuario " << idleMs << " ms" << std::endl;
    };
    app.shell->closeSettings();
    sample("0 ms");
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Visible; },
                        std::chrono::seconds(30)));
    const auto since = [&]
    { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count(); };
    if (since() < 300)
        rig.settle(static_cast<int>(300 - since()));
    sample("300 ms");
    if (since() < 1000)
        rig.settle(static_cast<int>(1000 - since()));
    sample("1000 ms");
    app.shot("08-11b-ajustes-cerrada-1000ms-" + tag, first);
    app.settle(500);
    const auto gapAfter = rack.pluginScreen()->editorPlacement();
    CHECK((gapAfter.y != gapBefore.y || gapAfter.height != gapBefore.height || gapAfter.width != gapBefore.width));
    const auto node = editorNode(rig, first);
    REQUIRE(node.is_object());
    CHECK(node["visibility"] == "visible");
    const auto applied = boundsOf(node);
    CHECK(applied.getY() >= gapAfter.y - 1); // dentro del hueco nuevo, nunca fuera
    CHECK(applied.getBottom() <= gapAfter.y + gapAfter.height + 1);
    CHECK(applied.getWidth() <= gapAfter.width + 1);
    CHECK(outcomesOf(rig, "editor.close") == closesBefore);
    std::cout << "[08] ws114 " << tag << " Ajustes sobre el panel: hueco antes (" << gapBefore.x << "," << gapBefore.y
              << " " << gapBefore.width << "x" << gapBefore.height << "), despues de Tactil (" << gapAfter.x << ","
              << gapAfter.y << " " << gapAfter.width << "x" << gapAfter.height << "), ventana del editor "
              << applied.getWidth() << "x" << applied.getHeight() << std::endl;
    app.shot("08-11-ajustes-cerrada-editor-en-hueco-nuevo-" + tag, first);
    {
        auto normal = app.shell->appearance();
        normal.density = Density::Normal;
        app.shell->applyAppearance(normal); // de vuelta a Normal para seguir con el recorrido
        app.settle(300);
    }
    REQUIRE(rack.pluginScreen()->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    app.settle(300);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Hidden; },
                        std::chrono::seconds(30)));
    CHECK(rack.chainVisible());

    // ---- (3) Cambiar de modo con el panel abierto: editor.hide, no close
    rack.openPluginFromChain(first);
    REQUIRE(rack.pluginScreenVisible());
    app.openGuarded(first, "segundo panel desde la Cadena");
    REQUIRE(app.digit(3)); // Cues con el panel abierto
    CHECK_FALSE(rack.pluginScreenVisible());
    CHECK(rack.snapshotsVisible());
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Hidden; },
                        std::chrono::seconds(30)));
    CHECK(outcomesOf(rig, "editor.close") == closesBefore);
    app.shot("08-12-cambio-de-modo-con-panel-" + tag);

    // ---- (4) SHOW: todos los modos accesibles y el contenido bloqueado por el motor
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    app.settle(300);
    CHECK(rack.topBar().showSwitch().isVisible());
    CHECK(rack.topBar().panicButton().isVisible());
    REQUIRE(app.digit(2));
    CHECK(rack.chainVisible()); // la Cadena se abre con SHOW, en sólo lectura
    CHECK(bar.modeButton(Mode::Chain).getAlpha() == 1.0f);
    CHECK(bar.modeButton(Mode::Channels).getAlpha() == 1.0f); // WS-114 (c): ningún modo se atenúa con SHOW
    // El motor rechaza el contenido: quitar el plugin y abrir la biblioteca
    CHECK(rack.runAction("remove:" + juce::String(toString(first))) == "Bloqueado por el modo SHOW");
    rack.runAction("view:plugins");
    CHECK_FALSE(rack.pluginsVisible()); // el cajón no se abre con SHOW
    app.settle(300);
    // La barrera es el motor: el mismo comando por el protocolo, sin pasar por la UI, responde show.locked
    const auto raw = sendRaw(rig, PluginRemove{first});
    REQUIRE(raw.has_value());
    CHECK_FALSE(raw->ok);
    REQUIRE(raw->error.has_value());
    CHECK(raw->error->code == ErrorCode::ShowLocked);
    std::cout << "[08] ws114 " << tag << " plugin.remove con SHOW: show.locked" << std::endl;
    const auto rawLoad = sendRaw(rig, PluginMove{first, channel, 0});
    REQUIRE(rawLoad.has_value());
    CHECK_FALSE(rawLoad->ok);
    CHECK(channelOf(rig, first) == channel); // el plugin sigue donde estaba
    app.shot("08-13-show-cadena-bloqueada-" + tag);
    REQUIRE(app.digit(3));
    CHECK(rack.snapshotsVisible());
    app.shot("08-14-show-cues-" + tag);
    REQUIRE_FALSE(app.digit(6)); // WS-227: la 6 no hace nada tampoco con SHOW
    CHECK(rack.snapshotsVisible());
    REQUIRE(app.digit(1));
    // Pánico y recall en cualquier modo, también con SHOW (invariante 3)
    CHECK(rig.source.setPanic(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().panic.on; }));
    CHECK(rig.source.setPanic(false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().panic.on; }));
    CHECK(rig.source.setShowMode(false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().showMode; }));

    // ---- Limpieza: nada de ventanas vivas al terminar
    REQUIRE(rig.source.closeEditor(first) == CommandResult::Ok);
    const bool clean = rig.waitFor([&] { return rig.rawState()["editors"].empty(); }, std::chrono::seconds(30));
    INFO("editores que siguen vivos: " << rig.rawState()["editors"].dump());
    REQUIRE(clean);
    std::cout << "[08] ws114 " << tag << ": recorrido completo con el motor real" << std::endl;
}

bool realPluginTestsEnabled()
{
    return envText("WS_PLUGIN_TESTS") == "1";
}
} // namespace

TEST_CASE("ws114 real: the five modes by key, the panel over the Chain with Esc back and SHOW by content",
          "[ws114][real][window]")
{
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    EditorRig rig;
    const auto first = rig.addPlugin(kEditorPlugin);
    const auto second = rig.addPlugin(kSecondEditorPlugin);
    REQUIRE(first.value != 0);
    REQUIRE(second.value != 0);
    runFlow(rig, first, second, "probe");
}

TEST_CASE("ws114 real plugins: the same flow with TDR Nova and Supermassive", "[ws114][real][window][plugins]")
{
    if (!realPluginTestsEnabled())
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    namespace fsx = std::filesystem;
    const fsx::path source = envText("WS_PLUGIN_TESTS_VST3_DIR", "C:/Program Files/Common Files/VST3");
    const auto names = test::real_plugins::allowedVst3(); // WS-255: TDR Nova y Supermassive (antes Pro-Q 4, en trial)
    // Una carpeta propia con copias de los dos .vst3: el escaner real no recorre las otras decenas de plugins
    const auto dir = fsx::temp_directory_path() / ("ws114-vst3-" + std::to_string(std::random_device{}()));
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
    runFlow(rig, first, second, "real");
}
