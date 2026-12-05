// WS-124: cuatro casos de la matriz «Capas sobre el editor nativo» con la app COMPLETA (AppShell
// sobre ProtocolRackSource) contra el motor real en proceso (audio simulado) y un plugin con editor nativo. Las
// ventanas del editor las crea el motor en las pantallas virtuales del host de editores (WS-068), a la derecha de todas
// las reales y nunca dentro del escritorio, sin pedir el primer plano y sólo tras comprobar el primer plano por pid y
// la inactividad del usuario ANTES DE CADA APERTURA (también de cada restauración); si no se puede, SKIP con el motivo.
// Sin entrada simulada: nada de teclado ni de ratón del sistema, sólo llamadas a la API pública de la app.
//
//   1. Ajustes sobre el panel: el editor se oculta (editor.hide, nunca close) y vuelve en el hueco.
//   2. Cambio de densidad y de tema con el panel abierto (bajo Ajustes): el editor vuelve en el hueco nuevo.
//   3. Diálogo modal (cierre de la ventana con la sesión sucia) sobre el panel: igual.
//   4. Paleta sobre una ventana flotante: la flotante persiste (hallazgo de la auditoría: puede tapar la capa).
//
// Dos TEST_CASE con el mismo recorrido: con los plugins de prueba (siempre que se pueda abrir una ventana) y con TDR
// Nova y Valhalla Supermassive (sólo con WS_PLUGIN_TESTS=1; WS-255: sólo gratuitos, antes Pro-Q 4). Con
// WS_124_OUT=<carpeta> cada estado se guarda como PNG (la captura de la propia app con la ventana del motor compuesta
// en el hueco del panel). El registro dice el HWND y el pid del primer plano al empezar, tras cada apertura y al
// terminar. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "Ws124RealSupport.h"

namespace
{
/// Los cuatro casos con el motor real. `first` y `second` son plugins con editor nativo.
void runLayers(EditorRig& rig, PluginId first, PluginId second, const std::string& tag)
{
    const fs::path outDir = envText("WS_124_OUT").empty() ? fs::path{} : fs::path(envText("WS_124_OUT"));
    ForegroundLog fg;
    fg.note("inicio " + tag);
    const auto initialPid = fg.last.pid;
    App app(rig, outDir);
    auto& rack = app.rack();
    const int closesBefore = outcomesOf(rig, "editor.close");
    app.settle(300);

    // ---- Caso 1: Ajustes sobre el panel
    rack.showPluginScreen(true, first);
    REQUIRE(rack.pluginScreenVisible());
    app.openGuarded(first, "panel del plugin");
    fg.note("1 panel abierto");
    std::cout << "[08] 08-01 tras abrir (ya +1500 ms): no negros "
              << nonBlackPercent(captureWindow(freshWindow(rig, first, "08-01 +1500 ms"))) << " %" << std::endl;
    app.settle(1000); // la ventana sin marco tarda en pintar: se mide a 300 y 1000 ms
    app.shot("08-01-panel-abierto-" + tag, first);
    REQUIRE(editorNode(rig, first)["visibility"] == "visible");
    app.shell->openSettings(SettingsSection::Appearance);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Hidden; },
                        std::chrono::seconds(30)));
    CHECK(rack.pluginScreen()->hiddenByCover());
    CHECK(outcomesOf(rig, "editor.close") == closesBefore); // editor.hide, nunca close
    CHECK(editorNode(rig, first)["visibility"] == "hidden");
    app.settle(300);
    app.shot("08-02-ajustes-sobre-panel-editor-oculto-" + tag);
    std::cout << "[08] ws124 " << tag << " caso 1: Ajustes abierta, editor oculto en el motor, la capa se ve entera"
              << std::endl;
    WS124_BEFORE_RESTORE(app);
    app.shell->closeSettings();
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Visible; },
                        std::chrono::seconds(30)));
    app.settle(800);
    fg.note("1 editor restaurado");
    {
        const auto gap = rack.pluginScreen()->editorPlacement();
        const auto applied = boundsOf(editorNode(rig, first));
        CHECK(applied.getY() >= gap.y - 1);
        CHECK(applied.getBottom() <= gap.y + gap.height + 1);
        CHECK(applied.getWidth() <= gap.width + 1);
    }
    app.shot("08-03-ajustes-cerrada-editor-en-hueco-" + tag, first);

    // ---- Caso 2: cambio de densidad y de tema con el panel abierto (bajo Ajustes)
    const auto gapBefore = rack.pluginScreen()->editorPlacement();
    app.shell->openSettings(SettingsSection::Appearance);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Hidden; },
                        std::chrono::seconds(30)));
    auto appearance = app.shell->appearance();
    appearance.density = Density::Touch;
    appearance.theme = ThemeMode::Light;
    app.shell->applyAppearance(appearance);
    app.settle(300);
    CHECK(rig.source.pluginDetail(first).editor == EditorStatus::Hidden); // sigue oculto con Ajustes abierta
    app.shot("08-04-ajustes-tactil-claro-editor-oculto-" + tag);
    WS124_BEFORE_RESTORE(app);
    const auto t0 = std::chrono::steady_clock::now();
    app.shell->closeSettings();
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Visible; },
                        std::chrono::seconds(30)));
    const auto since = [&]
    { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count(); };
    if (since() < 1000)
        rig.settle(static_cast<int>(1000 - since()));
    app.tick();
    app.shot("08-08-panel-nova-recortado-" + tag, first,
             true); // a 1000 ms: el aviso del panel y el editor dentro del hueco
    const auto gapAfter = rack.pluginScreen()->editorPlacement();
    CHECK((gapAfter.y != gapBefore.y || gapAfter.height != gapBefore.height || gapAfter.width != gapBefore.width));
    const auto node = editorNode(rig, first);
    REQUIRE(node.is_object());
    CHECK(node["visibility"] == "visible");
    const auto applied = boundsOf(node);
    CHECK(applied.getY() >= gapAfter.y - 1); // lo que el motor publica cabe en el hueco nuevo
    CHECK(applied.getBottom() <= gapAfter.y + gapAfter.height + 1);
    CHECK(applied.getWidth() <= gapAfter.width + 1);
    CHECK(outcomesOf(rig, "editor.close") == closesBefore);
    std::cout << "[08] ws124 " << tag << " caso 2: hueco antes (" << gapBefore.x << "," << gapBefore.y << " "
              << gapBefore.width << "x" << gapBefore.height << "), tras Tactil y tema claro (" << gapAfter.x << ","
              << gapAfter.y << " " << gapAfter.width << "x" << gapAfter.height << "); el motor publica "
              << applied.getWidth() << "x" << applied.getHeight() << " y la ventana real mide "
              << realWindowText(rig, first)
              << " (si difieren es el defecto del motor WS-126: el plugin deshace la escala)" << std::endl;
    fg.note("2 editor en el hueco nuevo");
    app.shot("08-05-densidad-cambiada-editor-en-hueco-nuevo-" + tag, first);
    {
        auto normal = app.shell->appearance();
        normal.density = Density::Normal;
        normal.theme = ThemeMode::Dark;
        app.shell->applyAppearance(normal);
        app.settle(500);
    }

    // ---- Caso 3: diálogo modal (cierre de la ventana con la sesión sucia) sobre el panel
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Visible; },
                        std::chrono::seconds(30)));
    app.shell->showCloseView(describeClose({true, ConnectionStatus::Connected, true, false, true, "Show"}));
    REQUIRE(app.shell->closePanelVisible());
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Hidden; },
                        std::chrono::seconds(30)));
    CHECK(outcomesOf(rig, "editor.close") == closesBefore);
    app.settle(300);
    app.shot("08-06-dialogo-de-cierre-editor-oculto-" + tag);
    std::cout << "[08] ws124 " << tag << " caso 3: dialogo de cierre abierto, editor oculto" << std::endl;
    WS124_BEFORE_RESTORE(app);
    app.shell->hideClosePanel(); // Cancelar
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Visible; },
                        std::chrono::seconds(30)));
    app.settle(500);
    CHECK(outcomesOf(rig, "editor.close") == closesBefore);
    fg.note("3 editor restaurado");

    // Fin del panel: Esc vuelve al Rack con editor.hide
    REQUIRE(rack.pluginScreen()->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    app.settle(300);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Hidden; },
                        std::chrono::seconds(30)));

    // ---- Caso 4: paleta sobre una ventana flotante
    WS124_BEFORE_FLOAT(rack.floatingEditors(), second);
    REQUIRE(rack.floatingEditors().open(second, false) == FloatingEditors::OpenResult::Opened);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(second).editor == EditorStatus::Visible; },
                        std::chrono::seconds(30)));
    app.settle(800);
    fg.note("4 flotante abierta");
    const auto floatingBefore = editorNode(rig, second);
    REQUIRE(floatingBefore.is_object());
    app.shell->openPalette();
    REQUIRE(app.shell->paletteVisible());
    app.settle(400);
    // WS-128: la flotante cae bajo la paleta, así que se oculta (editor.hide) mientras la capa esté abierta
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(second).editor == EditorStatus::Hidden; },
                        std::chrono::seconds(30)));
    CHECK(editorNode(rig, second)["visibility"] == "hidden");
    CHECK(outcomesOf(rig, "editor.close") == closesBefore);
    app.shot("08-07-paleta-con-flotante-abierta-" + tag);
    std::cout << "[08] ws124 " << tag << " caso 4: paleta abierta, la flotante (WS-128) se oculta; estaba en "
              << floatingBefore["bounds"].dump()
              << " (pantalla virtual del host de editores, fuera de la ventana de la app: el solape real depende de "
                 "donde el usuario coloque la flotante; ver la matriz, fila floating-palette)"
              << std::endl;
    WS124_BEFORE_FLOAT(rack.floatingEditors(), second); // guarda antes de que la ventana reaparezca
    app.shell->closePalette();
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(second).editor == EditorStatus::Visible; },
                        std::chrono::seconds(30)));
    app.settle(300);
    rack.floatingEditors().closeAll();
    app.settle(300);

    // ---- Limpieza: nada de ventanas vivas al terminar
    (void)rig.source.closeEditor(first);
    (void)rig.source.closeEditor(second);
    const bool clean = rig.waitFor([&] { return rig.rawState()["editors"].empty(); }, std::chrono::seconds(30));
    INFO("editores que siguen vivos: " << rig.rawState()["editors"].dump());
    REQUIRE(clean);
    fg.note("fin " + tag);
    // La prueba nunca se queda con el primer plano que no tenia
    CHECK_FALSE((fg.last.pid == ownPid() && initialPid != ownPid()));
    std::cout << "[08] ws124 " << tag << ": los cuatro casos con el motor real" << std::endl;
}

bool realPluginTestsEnabled()
{
    return envText("WS_PLUGIN_TESTS") == "1";
}
} // namespace

TEST_CASE("ws124 real: four layers over the native editor with the probe plugins", "[ws124][real][window]")
{
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    EditorRig rig;
    const auto first = rig.addPlugin(kEditorPlugin);
    const auto second = rig.addPlugin(kSecondEditorPlugin);
    REQUIRE(first.value != 0);
    REQUIRE(second.value != 0);
    runLayers(rig, first, second, "probe");
}

TEST_CASE("ws124 real plugins: the same four layers with TDR Nova and Supermassive", "[ws124][real][window][plugins]")
{
    if (!realPluginTestsEnabled())
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    namespace fsx = std::filesystem;
    const fsx::path source = envText("WS_PLUGIN_TESTS_VST3_DIR", "C:/Program Files/Common Files/VST3");
    const auto names = test::real_plugins::allowedVst3(); // WS-255: TDR Nova y Supermassive (antes Pro-Q 4, en trial)
    // Una carpeta propia con copias de los dos .vst3: el escaner real no recorre las otras decenas de plugins
    const auto dir = fsx::temp_directory_path() / ("ws124-vst3-" + std::to_string(std::random_device{}()));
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
    runLayers(rig, first, second, "real");
}
