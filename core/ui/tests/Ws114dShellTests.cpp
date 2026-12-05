// WS-114 (d): el modo Mapping dentro de AppShell, sobre el motor simulado (MockEngine). Cubre el enlace entre Ajustes y
// Mapping en los dos sentidos, la tecla 5 y la paleta, y los casos del pánico que antes vivían en Ajustes › MIDI. Sin
// ventanas reales ni entrada simulada del sistema: las pulsaciones se construyen con juce::KeyPress. Nombres de
// TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/KeyBridge.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct Rig
{
    explicit Rig(Density density = Density::Normal, int w = 1280, int h = 760)
    {
        std::string error;
        REQUIRE(
            MockEngine::loadFile(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline",
                                 MockScenario::Demo, kReferenceLimits, mock, error));
        AppShellOptions o;
        o.density = density;
        o.animate = false;
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(*mock, o);
        shell->setSize(w, h);
        shell->setTextFocusProbe([] { return false; });
        shell->refresh(now);
    }
    void tick()
    {
        now += 100;
        shell->refresh(now);
    }
    bool digit(int n)
    {
        return shell->keyPressed(keyPressFromChord(KeyChord{digitKey(n), false, false, false}));
    }
    MappingView& mapping()
    {
        REQUIRE(shell->rack().mappingVisible());
        return *shell->rack().mappingView();
    }
    std::unique_ptr<MockEngine> mock;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws114d shell: key 5 and the palette open Mapping, also with SHOW",
                 "[ws114][ws114d][shell]")
{
    Rig r;
    CHECK(r.digit(5));
    CHECK(r.shell->rack().currentMode() == Mode::Mapping);
    CHECK(r.shell->rack().mappingVisible());
    CHECK(r.digit(1));
    CHECK(r.shell->rack().currentMode() == Mode::Rack);

    r.shell->openPalette();
    r.shell->palette().setQuery("mapping");
    REQUIRE(r.shell->palette().results().size() == 1);
    CHECK(r.shell->palette().results()[0].action == PaletteAction::ShowMapping);
    CHECK(r.shell->palette().results()[0].hint == "5");
    CHECK(r.shell->palette().runSelected());
    CHECK(r.shell->rack().mappingVisible());

    REQUIRE(r.mock->setShowMode(true) == CommandResult::Ok);
    r.tick();
    CHECK(r.digit(1));
    r.shell->openPalette();
    r.shell->palette().setQuery("mapping");
    REQUIRE(r.shell->palette().results().size() == 1); // con SHOW el modo sigue en la paleta
    CHECK(r.shell->palette().runSelected());
    CHECK(r.shell->rack().mappingVisible());
    CHECK_FALSE(r.mapping().editable());
}

TEST_CASE_METHOD(JuceFixture, "ws114d shell: the link in the MIDI settings and the header link go both ways",
                 "[ws114][ws114d][shell]")
{
    Rig r;
    r.shell->openSettings(SettingsSection::Midi);
    REQUIRE(r.shell->settingsVisible());
    REQUIRE(r.shell->settings().openMappingButton() != nullptr);
    r.shell->settings().openMappingButton()->onClick();
    CHECK_FALSE(r.shell->settingsVisible());
    CHECK(r.shell->rack().mappingVisible());

    // «Ajustes › MIDI» de la cabecera abre Ajustes en la sección MIDI, sobre Mapping.
    r.mapping().settingsLink().onClick();
    CHECK(r.shell->settingsVisible());
    CHECK(r.shell->settings().section() == SettingsSection::Midi);
    CHECK(r.shell->rack().mappingVisible());
    // Elegir otro modo cierra Ajustes (como siempre).
    r.shell->rack().modeBar().modeButton(Mode::Rack).onClick();
    CHECK_FALSE(r.shell->settingsVisible());
    CHECK(r.shell->rack().currentMode() == Mode::Rack);
}

TEST_CASE_METHOD(JuceFixture, "ws114d shell: the panic row learns a MIDI note and can remove it",
                 "[ws114][ws114d][shell][panic]")
{
    Rig r;
    r.shell->rack().showMode(Mode::Mapping);
    r.tick();
    auto& mv = r.mapping();
    auto* panic = mv.rowViewById("panic");
    REQUIRE(panic != nullptr);
    CHECK(panic->learnButton().text() == "Aprender");
    CHECK(panic->learnButton().isEnabled());
    CHECK(panic->row().detail == "Sin asignar");
    CHECK_FALSE(panic->removeButton().isEnabled());

    panic->learnButton().onClick();
    r.tick();
    panic = mv.rowViewById("panic");
    REQUIRE(panic != nullptr);
    CHECK(panic->learnButton().text() == "Cancelar");
    CHECK(panic->row().learning);

    // El motor simulado "recibe" la nota en el segundo update().
    r.mock->update(1.0);
    r.mock->update(2.0);
    r.tick();
    r.tick();
    CHECK(mv.rowViewById("panic") == nullptr);
    REQUIRE(r.mock->state().control.bindings.size() == 1);
    auto* assigned = mv.rowViewById(bindingIdToString(r.mock->state().control.bindings[0].id));
    REQUIRE(assigned != nullptr);
    CHECK(assigned->row().kind == MappingRow::Kind::Panic);
    CHECK(assigned->row().detail == "Nota 36 · canal 10");
    CHECK(assigned->removeButton().isEnabled());

    assigned->removeButton().onClick();
    r.tick();
    CHECK(r.mock->state().control.bindings.empty());
    REQUIRE(mv.rowViewById("panic") != nullptr);
    CHECK_FALSE(mv.rowViewById("panic")->row().assigned);
}

TEST_CASE_METHOD(JuceFixture, "ws114d shell: learning the panic MIDI is disabled in SHOW with the reason",
                 "[ws114][ws114d][shell][panic][show]")
{
    Rig r;
    REQUIRE(r.mock->learnPanic() == CommandResult::Ok);
    r.mock->update(1.0);
    r.mock->update(2.0); // deja un binding asignado
    REQUIRE(r.mock->setShowMode(true) == CommandResult::Ok);
    r.shell->rack().showMode(Mode::Mapping);
    r.tick();
    auto& mv = r.mapping();
    REQUIRE(r.mock->state().control.bindings.size() == 1);
    auto* row = mv.rowViewById(bindingIdToString(r.mock->state().control.bindings[0].id));
    REQUIRE(row != nullptr);
    CHECK_FALSE(row->learnButton().isEnabled());
    CHECK_FALSE(row->removeButton().isEnabled());
    CHECK(row->row().assigned); // el pedal ya aprendido sigue ahí y funcionando
    CHECK(mv.lockText().contains("SHOW"));
    CHECK(r.mock->learnPanic() == CommandResult::Locked);
    CHECK(r.mock->setPanic(true) == CommandResult::Ok);
}
