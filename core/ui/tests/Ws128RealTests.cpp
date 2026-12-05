// WS-128: ninguna capa de la app queda debajo de un editor nativo, con la app COMPLETA contra el motor real en proceso
// (audio simulado). Las ventanas las crea el motor en las pantallas virtuales del host de editores (WS-068), nunca
// dentro del escritorio, sin pedir el primer plano y sólo tras comprobar el primer plano por pid y la inactividad del
// usuario ANTES DE CADA APERTURA y de cada restauración; si no se puede, SKIP con el motivo. Sin entrada simulada.
//
//   1. Una ventana flotante (TDR Nova) bajo la paleta: la paleta la oculta (editor.hide, nunca close), se ve entera y,
//      al cerrarla, la flotante vuelve exactamente a su sitio.
//   2. Con el editor acoplado en el hueco, la línea de motivo y el indicador «Avisos» (WS-253 a: ya no hay avisos
//   flotantes)
//      quedan fuera del hueco.
//
// Dos TEST_CASE con el mismo recorrido: plugins de prueba (siempre que se pueda abrir una ventana) y TDR Nova y
// Supermassive (WS-255: sólo gratuitos, antes Pro-Q 4)
// (sólo con WS_PLUGIN_TESTS=1). Con WS_128_OUT=<carpeta> cada estado se guarda como PNG (la app con las ventanas del
// motor compuestas). Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "TestTmp.h" // WS-278
#include "Ws124RealSupport.h"

namespace
{
juce::Rectangle<int> screenRectOf(const json& node)
{
    return boundsOf(node);
}

void runWs128(EditorRig& rig, PluginId first, PluginId second, const std::string& tag)
{
    const fs::path outDir = envText("WS_128_OUT").empty() ? fs::path{} : fs::path(envText("WS_128_OUT"));
    ForegroundLog fg;
    fg.note("inicio " + tag);
    const auto initialPid = fg.last.pid;
    App app(rig, outDir);
    auto& rack = app.rack();
    const int closesBefore = outcomesOf(rig, "editor.close");
    app.settle(300);

    // ---- (1) Flotante bajo la paleta
    WS124_BEFORE_FLOAT(rack.floatingEditors(), first);
    REQUIRE(rack.floatingEditors().open(first, false) == FloatingEditors::OpenResult::Opened);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Visible; },
                        std::chrono::seconds(30)));
    app.settle(1500);
    fg.note("1 flotante abierta");
    const auto before = editorNode(rig, first);
    REQUIRE(before.is_object());
    const auto floatRect = screenRectOf(before);
    app.shell->openPalette();
    REQUIRE(app.shell->paletteVisible());
    app.tick();
    const auto paletteBox = app.shell->palette().localAreaToGlobal(app.shell->palette().box());
    std::cout << "[08] ws128 " << tag << " flotante " << floatRect.toString() << " y caja de la paleta "
              << paletteBox.toString() << " (pantalla)" << std::endl;
    REQUIRE(floatRect.intersects(paletteBox)); // la flotante cae bajo la paleta: el caso que se audita
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Hidden; },
                        std::chrono::seconds(30)));
    CHECK(editorNode(rig, first)["visibility"] == "hidden");
    {
        const auto hw = freshWindow(rig, first, "paleta abierta"); // HWND, IsWindow, IsWindowVisible y rect en el log
#if defined(_WIN32)
        auto* h = reinterpret_cast<HWND>(static_cast<std::intptr_t>(hw));
        CHECK_FALSE((h != nullptr && IsWindow(h) && IsWindowVisible(h))); // oculta de verdad en el sistema
#else
        (void)hw;
#endif
    }
    CHECK(outcomesOf(rig, "editor.close") == closesBefore); // editor.hide, nunca close
    CHECK(rack.floatingEditors().contains(first));          // oculta, no cerrada
    app.settle(300);
    app.shot("08-01-paleta-sobre-flotante-oculta-" + tag);
    std::cout << "[08] ws128 " << tag << " paleta abierta: la flotante se ocultó en el motor y la paleta se ve entera"
              << std::endl;
    WS124_BEFORE_FLOAT(rack.floatingEditors(), first); // guarda también antes de restaurar la ventana
    app.shell->closePalette();
    for (const auto& o : rig.outcomes)
        if (o.type.rfind("editor.", 0) == 0)
            std::cout << "[08] ws128 " << tag << " resultado " << o.type << " " << toString(o.plugin)
                      << " ok=" << (o.result == CommandResult::Ok) << " " << o.errorCode << " " << o.message
                      << std::endl;
    std::cout << "[08] ws128 " << tag << " paleta visible=" << app.shell->paletteVisible()
              << " ocultas por capa=" << rack.floatingEditors().hiddenByCoverCount() << std::endl;
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Visible; },
                        std::chrono::seconds(30)));
    app.settle(800);
    fg.note("1 flotante restaurada");
    const auto after = editorNode(rig, first);
    CHECK(after["visibility"] == "visible");
    CHECK(screenRectOf(after).getPosition() == floatRect.getPosition()); // vuelve a su sitio
    CHECK(outcomesOf(rig, "editor.close") == closesBefore);
    app.shot("08-02-paleta-cerrada-flotante-de-vuelta-" + tag);
    rack.floatingEditors().closeAll();
    app.settle(300);

    // ---- (2) La línea de motivo y el indicador, fuera del hueco con el editor acoplado (WS-253 a: ya no hay avisos
    //          flotantes que apartar)
    rack.showPluginScreen(true, second);
    REQUIRE(rack.pluginScreenVisible());
    app.openGuarded(second, "panel del plugin");
    fg.note("2 panel abierto");
    rack.showReason("Aviso del Rack de prueba");
    rack.resized();
    app.settle(500);
    const auto gap = rack.pluginScreen()->editorPlacement();
    const juce::Rectangle<int> hueco(gap.x, gap.y, gap.width, gap.height);
    const auto lineBefore = rack.modeBar().reasonArea();
    {
        const auto onScreen = rack.modeBar().localAreaToGlobal(lineBefore);
        INFO("linea " << onScreen.toString() << " hueco " << hueco.toString());
        CHECK_FALSE(lineBefore.isEmpty());
        CHECK_FALSE(onScreen.intersects(hueco));
        const auto indicator = rack.topBar().indicator().getScreenBounds();
        CHECK_FALSE(indicator.intersects(hueco));
    }
    app.shot("08-03-linea-de-motivo-sobre-el-hueco-" + tag, second);
    static const backlinedsp::testing::ScratchDir reportDir(
        "ws128"); // WS-278 (M-3): el informe no queda suelto en la temporal
    app.shell->onChooseSavePath = [](const std::string&, std::function<void(const std::string&)> chosen)
    { chosen((reportDir.path() / "ws128-informe.md").string()); };
    app.shell->exportDiagnosticsAs();
    app.settle(500);
    // El informe guardado es una entrada de la lista (sólo se abre al tocar el indicador): no sale ninguna caja.
    CHECK_FALSE(app.shell->alertListOpen());
    std::cout << "[08] ws128 " << tag
              << " informe: entrada en la lista=" << app.shell->noticeCenter().contains("diagnostics.saved")
              << std::endl;
    app.shot("08-04-indicador-sobre-el-hueco-" + tag, second);

    // ---- (3) Al soltar el editor, la línea de motivo y el indicador siguen en su sitio
    REQUIRE(rack.pluginScreen()->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey))); // Esc: vuelve al Rack
    app.settle(600);
    rack.showReason("Aviso de vuelta abajo");
    rack.resized();
    app.settle(300);
    CHECK(rack.modeBar().reasonArea().getY() == lineBefore.getY());
    std::cout << "[08] ws128 " << tag << " línea de motivo y=" << rack.modeBar().reasonArea().getY()
              << " (alto de la vista " << rack.getHeight() << ")" << std::endl;
    app.shot("08-05-linea-de-motivo-sin-editor-" + tag);

    // ---- Limpieza: nada de ventanas vivas al terminar
    (void)rig.source.closeEditor(first);
    (void)rig.source.closeEditor(second);
    const bool clean = rig.waitFor([&] { return rig.rawState()["editors"].empty(); }, std::chrono::seconds(30));
    INFO("editores que siguen vivos: " << rig.rawState()["editors"].dump());
    REQUIRE(clean);
    fg.note("fin " + tag);
    CHECK_FALSE((fg.last.pid == ownPid() && initialPid != ownPid()));
    std::cout << "[08] ws128 " << tag << ": recorrido completo con el motor real" << std::endl;
}

bool realPluginTestsEnabled()
{
    return envText("WS_PLUGIN_TESTS") == "1";
}
} // namespace

TEST_CASE("ws128 real: a floating window under the palette and notices out of the gap with the probe plugins",
          "[ws128][real][window]")
{
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    EditorRig rig;
    const auto first = rig.addPlugin(kEditorPlugin);
    const auto second = rig.addPlugin(kSecondEditorPlugin);
    REQUIRE(first.value != 0);
    REQUIRE(second.value != 0);
    runWs128(rig, first, second, "probe");
}

TEST_CASE("ws128 real plugins: the same with TDR Nova and Supermassive", "[ws128][real][window][plugins]")
{
    if (!realPluginTestsEnabled())
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    namespace fsx = std::filesystem;
    const fsx::path source = envText("WS_PLUGIN_TESTS_VST3_DIR", "C:/Program Files/Common Files/VST3");
    const auto names = test::real_plugins::allowedVst3(); // WS-255: TDR Nova y Supermassive (antes Pro-Q 4, en trial)
    const auto dir = fsx::temp_directory_path() / ("ws128-vst3-" + std::to_string(std::random_device{}()));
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
    const auto first = rig.addPlugin(find("Nova"), 5);
    const auto second = rig.addPlugin(find("Supermassive"), 5); // WS-255: antes Pro-Q 4; estéreo, al canal Bus
    REQUIRE(first.value != 0);
    REQUIRE(second.value != 0);
    REQUIRE(rig.source.pluginDetail(first).hasEditor);
    REQUIRE(rig.source.pluginDetail(second).hasEditor);
    runWs128(rig, first, second, "real");
}
