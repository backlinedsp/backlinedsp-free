// WS-092: lógica pura del editor nativo por defecto. Preferencia «Abrir el editor del plugin al entrar» (ui-prefs.json
// y resolución de la apariencia), proyección del handle y del marco del editor en el estado de la pantalla de plugin, y
// las órdenes editor.* nuevas de MockEngine (colocación al mostrar, handle de `result.window`). Sin ventanas.
// Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/PluginScreenState.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
namespace fs = std::filesystem;

struct TempDir
{
    TempDir()
    {
        path = fs::temp_directory_path() / ("ws092-" + std::to_string(std::random_device{}()));
        fs::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
    fs::path path;
};

std::unique_ptr<MockEngine> demoEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok =
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}
} // namespace

TEST_CASE("ws092 prefs: openEditorOnEnter ya no existe (WS-113): se ignora y no se vuelve a escribir",
          "[ws092][prefs][ws113]")
{
    TempDir dir;
    {
        std::ofstream out(dir.path / UiPrefs::kFileName, std::ios::trunc);
        out << R"({"version":1,"openEditorOnEnter":false,"density":"touch"})";
    }
    UiPrefs prefs(dir.path);
    REQUIRE(prefs.load());
    CHECK(prefs.density == Density::Touch); // lo demás se conserva
    REQUIRE(prefs.save());
    std::ifstream in(dir.path / UiPrefs::kFileName);
    const std::string written((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(written.find("openEditorOnEnter") == std::string::npos);
    CHECK(written.find("touch") != std::string::npos);
}

TEST_CASE("ws092 prefs: un valor que no es booleano se ignora y el archivo sigue sirviendo", "[ws092][prefs]")
{
    TempDir dir;
    {
        std::ofstream out(dir.path / UiPrefs::kFileName, std::ios::trunc);
        out << R"({"version":1,"openEditorOnEnter":"quizas","theme":"light"})";
    }
    UiPrefs prefs(dir.path);
    REQUIRE(prefs.load());
    CHECK(prefs.theme == ThemeMode::Light);
}

TEST_CASE("ws092 prefs: la apariencia compara por valor", "[ws092][prefs]")
{
    Appearance a;
    Appearance b = a;
    b.reduceMotion = true;
    CHECK_FALSE(a == b);
    CHECK(a == Appearance{});
}

TEST_CASE("ws092 projection: el estado de la pantalla lleva el handle y el marco del editor", "[ws092][state]")
{
    auto engine = demoEngine();
    engine->setEditorHandleOnOpen(777);
    const PluginId id{3};
    REQUIRE(engine->pluginDetail(id).hasEditor);
    CHECK(buildPluginScreenState(engine->state(), id, engine->pluginDetail(id)).editorHandle == 0);

    EditorPlacement placement;
    placement.x = 10;
    placement.y = 20;
    placement.width = 640;
    placement.height = 480;
    placement.fullscreen = false;
    placement.frame = EditorFrame::None;
    REQUIRE(engine->openEditor(id, placement, EditorFocus{}) == CommandResult::Ok);
    const auto state = buildPluginScreenState(engine->state(), id, engine->pluginDetail(id));
    CHECK(state.editor == EditorStatus::Visible);
    CHECK(state.editorHandle == 777);
    CHECK(state.editorWindow.frame == "none");
    CHECK(state.editorWindow.width == 640);

    // Cerrar la ventana olvida el handle
    REQUIRE(engine->closeEditor(id) == CommandResult::Ok);
    CHECK(buildPluginScreenState(engine->state(), id, engine->pluginDetail(id)).editorHandle == 0);

    // Un plugin sin editor nunca expone handle
    const auto plain = buildPluginScreenState(engine->state(), PluginId{4}, engine->pluginDetail(PluginId{4}));
    CHECK(plain.editorHandle == 0);
}

TEST_CASE("ws092 mock: showEditorAt recoloca, conserva el marco de la ventana y exige que exista", "[ws092][mock]")
{
    auto engine = demoEngine();
    const PluginId id{3};
    EditorPlacement placement;
    placement.width = 500;
    placement.height = 300;
    placement.fullscreen = false;
    placement.frame = EditorFrame::None;
    // Sin ventana creada no hay nada que mostrar: se abre con editor.open
    CHECK(engine->showEditorAt(id, placement, EditorFocus{}) == CommandResult::Invalid);
    REQUIRE(engine->openEditor(id, placement, EditorFocus{}) == CommandResult::Ok);

    auto moved = placement;
    moved.x = 40;
    moved.y = 60;
    moved.frame = EditorFrame::Native; // el marco se decide al crear la ventana: se ignora
    REQUIRE(engine->showEditorAt(id, moved, EditorFocus{}) == CommandResult::Ok);
    const auto detail = engine->pluginDetail(id);
    CHECK(detail.placement.x == 40);
    CHECK(detail.placement.y == 60);
    CHECK(detail.placement.frame == "none");
    CHECK(engine->editorCalls().back().kind == MockEngine::EditorCall::Kind::Show);
    CHECK(engine->editorCalls().back().withPlacement);
    CHECK(engine->showEditorAt(PluginId{999}, moved, EditorFocus{}) == CommandResult::NotFound);
}
