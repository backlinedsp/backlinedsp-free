// WS-116 (b): cambio de tema en caliente con el panel de edición abierto sobre un plugin REAL, contra el motor real en
// proceso (audio simulado). El motor crea de verdad la ventana del editor: se abre en las pantallas virtuales del host
// de editores (WS-068, a la derecha de todas las reales), nunca dentro del escritorio, sin pedir el primer plano y sólo
// tras comprobar el primer plano por pid y la inactividad del usuario ANTES DE CADA APERTURA (WindowTestGate.h); si no
// se puede, SKIP con el motivo. Sin entrada simulada. Nombres de TEST_CASE sólo ASCII (ctest en Windows).
//
// Dos casos con el mismo recorrido (Estudio, Escenario, Consola y el clásico oscuro sobre el mismo panel):
//   - con el plugin de prueba (ProbeEditor): siempre que se pueda abrir una ventana;
//   - con un plugin VST3 real (Valhalla Supermassive; WS-255: sólo gratuitos, antes FabFilter Pro-Q 4): sólo con
//     WS_PLUGIN_TESTS=1.
// Las líneas que empiezan por "[06]" son las mediciones de WS-116. Con
// WS_116_OUT=<carpeta> cada estado se guarda como PNG (la captura de la propia app con la ventana del motor compuesta
// en el hueco).

#include "CaptureCompose.h"
#include "Ws032bSupport.h"

#include "backlinedsp/ui/FloatingEditors.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdlib>
#include <iomanip>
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

/// El panel (fuera del escritorio) con la ventana del motor compuesta dentro del hueco.
juce::Image composite(PluginScreen& screen, std::int64_t embedded)
{
    auto app = screen.createComponentSnapshot(screen.getLocalBounds(), true, 1.0f);
    if (screen.bodyBounds().isEmpty())
        return app;
    return captureCompose(app, captureLogical(embedded), screen.bodyBounds().getPosition(), screen.bodyBounds());
}

/// Mismo panel, mismo plugin, cinco temas seguidos sin cerrar el editor: lo que hace el usuario al pulsar un tema en
/// Ajustes con el panel abierto detrás (el panel se restila con `setStyle`, el motor no se entera).
void runThemes(EditorRig& rig, PluginId plugin, const std::string& tag)
{
    auto& screen = rig.makeScreen(plugin, EditorRig::offscreenOrigin());
    WS032B_BEFORE_OPEN(screen);
    screen.setAutoOpenAllowed(true); // tras la guarda
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(plugin).editor == EditorStatus::Visible; },
                        std::chrono::seconds(30)));
    rig.settle(1500); // primer pintado del editor
    const auto window = rig.source.pluginDetail(plugin).editorWindow;
    const fs::path out = envText("WS_116_OUT").empty() ? fs::path{} : fs::path(envText("WS_116_OUT"));

    int shot = 0;
    for (const auto mode : {ThemeMode::Estudio, ThemeMode::Escenario, ThemeMode::Consola, ThemeMode::Dark})
    {
        const auto t0 = std::chrono::steady_clock::now();
        screen.setStyle(Theme(mode), screen.density());
        screen.repaint();
        rig.settle(200);
        const auto img = composite(screen, window);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(img.isValid());
        // El editor sigue vivo y visible: cambiar de tema no lo cierra ni lo reabre.
        CHECK(rig.source.pluginDetail(plugin).editor == EditorStatus::Visible);
        CHECK(rig.source.pluginDetail(plugin).editorWindow == window);
        std::cout << "[06] ws116 " << tag << " tema " << themeName(mode) << ": restilado, pintado y captura en "
                  << std::fixed << std::setprecision(1) << ms << " ms (200 ms de espera incluidos)" << std::endl;
        if (!out.empty())
            savePng(img, out / ("08-" + std::to_string(++shot) + "-panel-" + tag + "-" + themeName(mode) + ".png"));
    }
    CHECK(rig.closed == 0);
    rig.source.setListener({});
    REQUIRE(rig.source.closeEditor(plugin) == CommandResult::Ok);
    const bool clean = rig.waitFor([&] { return rig.rawState()["editors"].empty(); }, std::chrono::seconds(30));
    INFO("editores que siguen vivos: " << rig.rawState()["editors"].dump());
    REQUIRE(clean);
}
} // namespace

TEST_CASE("ws116 real: cinco temas en caliente con el editor del plugin de prueba en el hueco", "[ws116][real][window]")
{
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    EditorRig rig;
    const auto plugin = rig.addPlugin(kEditorPlugin);
    REQUIRE(plugin.value != 0);
    runThemes(rig, plugin, "probe");
}

TEST_CASE("ws116 real plugins: cinco temas en caliente con Supermassive en el hueco", "[ws116][real][window][plugins]")
{
    if (envText("WS_PLUGIN_TESTS") != "1")
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    namespace fsx = std::filesystem;
    const fsx::path source = envText("WS_PLUGIN_TESTS_VST3_DIR", "C:/Program Files/Common Files/VST3");
    const std::vector<std::string> names{std::string(test::real_plugins::kSupermassive)}; // WS-255
    // Una carpeta propia con la copia del .vst3: el escaner real no recorre las otras decenas de plugins
    const auto dir = fsx::temp_directory_path() / ("ws116-vst3-" + std::to_string(std::random_device{}()));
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
    if (const auto why = copyAllowedRealVst3(source, names, dir); !why.empty())
        SKIP(why);
    EditorRig rig(dir);
    REQUIRE(rig.scan());
    const auto& catalog = rig.source.catalog();
    const auto it = std::find_if(catalog.begin(), catalog.end(), [&](const PluginDescription& d)
                                 { return d.ref.name.find("Supermassive") != std::string::npos; });
    REQUIRE(it != catalog.end());
    const auto plugin = rig.addPlugin(it->ref.name, 5); // Supermassive sólo acepta estéreo: al canal Bus del rig
    REQUIRE(plugin.value != 0);
    REQUIRE(rig.source.pluginDetail(plugin).hasEditor);
    runThemes(rig, plugin, "real");
}
