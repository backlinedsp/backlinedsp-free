// WS-035: pantalla de snapshots con widgets JUCE sin ventana, conectada a MockEngine. Nombres sólo ASCII.

#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/SnapshotsView.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/SnapshotLogic.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::unique_ptr<MockEngine> loadEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}

// La vista real conecta el oyente del motor; aqui lo hacemos a mano para que la pantalla se refresque sola.
struct Screen
{
    explicit Screen(MockEngine& e, Density d = Density::Normal) : engine(e), view(e)
    {
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(1280, 720);
        engine.setListener([this](const RackChange&) { view.refresh(); });
        view.onResult = [this](CommandResult r, const juce::String&) { last = r; };
        view.onStatus = [this](const juce::String& s, NoticeClass) { status = s; };
        view.refresh();
    }
    ~Screen()
    {
        engine.setListener({});
    }
    MockEngine& engine;
    SnapshotsView view;
    CommandResult last = CommandResult::Ok;
    juce::String status;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "Snapshots UI: la lista muestra un renglon por snapshot y selecciona el activo",
                 "[ui][snapshots][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    CHECK(s.view.rowCount() == 3);
    CHECK(s.view.selectedIndex() == 0); // el activo de la sesion
    s.view.select(2);
    CHECK(s.view.selectedIndex() == 2);
    CHECK(s.view.selectedId() == SnapshotId{3});
    // Seleccionar no hace recall: el Rack no cambia.
    CHECK(engine->state().activeSnapshotIndex == 0);
}

TEST_CASE_METHOD(JuceFixture, "Snapshots UI: Recall, la fila y anterior/siguiente cambian el estado del Rack",
                 "[ui][snapshots][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    const float gain0 = engine->state().channels[0].gainDb;

    s.view.select(2);
    s.view.recallSelected();
    CHECK(engine->state().activeSnapshotIndex == 2);
    CHECK(engine->state().channels[0].gainDb == gain0 + 1.0f);

    s.view.step(-1);
    CHECK(engine->state().activeSnapshotIndex == 1);
    CHECK(s.view.selectedIndex() == 1); // la seleccion sigue al activo
    s.view.step(-1);
    CHECK(engine->state().activeSnapshotIndex == 0);
    s.view.step(-1);
    CHECK(s.last == CommandResult::NoChange);

    s.view.recallIndex(2);
    CHECK(engine->state().activeSnapshotIndex == 2);
}

TEST_CASE_METHOD(JuceFixture, "Snapshots UI: guardar nuevo anade la fila y la selecciona", "[ui][snapshots][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.saveNew();
    CHECK(s.view.rowCount() == 4);
    CHECK(s.view.selectedIndex() == 3);
    CHECK(engine->state().activeSnapshotIndex == 3);
    CHECK(engine->state().snapshots.back().name == "Cue 4");
}

TEST_CASE_METHOD(JuceFixture, "Snapshots UI: renombrar abre el editor y valida el nombre", "[ui][snapshots][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.select(1);
    s.view.beginRename();
    CHECK(s.view.isRenaming());

    s.view.commitRename("   ");
    CHECK(s.view.isRenaming()); // vacio: sigue editando
    s.view.commitRename("  Estribillo ");
    CHECK_FALSE(s.view.isRenaming());
    CHECK(engine->state().snapshots[1].name == "Estribillo");

    s.view.beginRename();
    s.view.cancelRename();
    CHECK_FALSE(s.view.isRenaming());
    CHECK(engine->state().snapshots[1].name == "Estribillo");
}

TEST_CASE_METHOD(JuceFixture, "Snapshots UI: el color y el Program Change se asignan desde la pantalla",
                 "[ui][snapshots][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.select(1);
    s.view.setColourIndex(5);
    CHECK(engine->state().snapshots[1].colourArgb == kSnapshotColours[5]);

    // El selector numerico no pasa de 127 ni baja de 0, y asignar escribe canal y programa.
    s.view.setPendingChannel(7);
    s.view.setPendingProgram(500);
    CHECK(s.view.pendingProgram() == 127);
    s.view.setPendingProgram(-3);
    CHECK(s.view.pendingProgram() == 0);
    s.view.setPendingProgram(42);
    s.view.assignTrigger();
    REQUIRE(engine->state().snapshots[1].trigger.has_value());
    CHECK(engine->state().snapshots[1].trigger->channel == 7);
    CHECK(engine->state().snapshots[1].trigger->program == 42);

    s.view.clearTrigger();
    CHECK_FALSE(engine->state().snapshots[1].trigger.has_value());
    // Al cambiar de seleccion el selector toma el disparador del nuevo snapshot.
    s.view.select(0);
    s.view.select(1);
    CHECK(s.view.pendingProgram() == 1); // sin disparador: propone el numero de fila
}

TEST_CASE_METHOD(JuceFixture, "Snapshots UI: borrar exige mantener 1 s y se bloquea con SHOW",
                 "[ui][snapshots][widget][show]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.select(1);
    auto& del = s.view.deleteButton();

    // Un toque corto no borra y avisa de que hay que mantener pulsado.
    del.pressAt(0);
    del.releaseAt(120);
    CHECK(engine->state().snapshots.size() == 3);
    CHECK(s.status.contains("1 s"));
    // Doble toque tampoco: borrar solo admite pulsacion larga.
    del.pressAt(300);
    del.releaseAt(400);
    CHECK(engine->state().snapshots.size() == 3);

    del.pressAt(1000);
    del.tickAt(1600);
    CHECK(engine->state().snapshots.size() == 3);
    del.tickAt(2000);
    CHECK(engine->state().snapshots.size() == 2);
    CHECK(s.view.rowCount() == 2);
    CHECK(s.view.selectedIndex() == 1); // la fila vecina

    // Con SHOW activo el boton se atenua y tocarlo explica el bloqueo; el recall sigue funcionando.
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    s.view.refresh();
    CHECK(del.getAlpha() < 0.6f);
    del.pressAt(5000);
    del.tickAt(6500);
    del.releaseAt(6600);
    CHECK(engine->state().snapshots.size() == 2);
    CHECK(s.last == CommandResult::Locked);
    s.view.recallIndex(0);
    CHECK(s.last == CommandResult::Ok);
    CHECK(engine->state().activeSnapshotIndex == 0);
}

TEST_CASE_METHOD(JuceFixture, "Snapshots UI: con la lista vacia los botones avisan en vez de fallar",
                 "[ui][snapshots][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    while (!engine->state().snapshots.empty())
        REQUIRE(engine->deleteSnapshot(engine->state().snapshots.front().id) == CommandResult::Ok);
    CHECK(s.view.rowCount() == 0);
    CHECK(s.view.selectedIndex() == -1);

    s.view.recallSelected();
    CHECK(s.status.contains("seleccionado"));
    s.view.updateSelected();
    s.view.assignTrigger();
    s.view.beginRename();
    CHECK_FALSE(s.view.isRenaming());
    s.view.saveNew();
    CHECK(s.view.rowCount() == 1);
    CHECK(s.view.selectedIndex() == 0);
}

TEST_CASE_METHOD(JuceFixture, "Snapshots UI: la vista Rack abre la pantalla y el recall cambia las columnas",
                 "[ui][snapshots][widget]")
{
    auto engine = loadEngine();
    RackViewOptions options;
    options.animate = false;
    RackView rack(*engine, options);
    rack.setSize(1280, 800);

    CHECK_FALSE(rack.snapshotsVisible());
    rack.runAction("view:snapshots");
    REQUIRE(rack.snapshotsVisible());
    CHECK(rack.snapshotsView()->rowCount() == 3);

    const float before = engine->state().channels[0].gainDb;
    CHECK(rack.runAction("snapshot:recall:3") == "ok");
    CHECK(engine->state().channels[0].gainDb == before + 1.0f);
    CHECK(engine->state().activeSnapshotIndex == 2);

    CHECK(rack.runAction("snapshot:save") == "ok (4 snapshots)");
    CHECK(rack.runAction("snapshot:rename:Final") == "ok");
    CHECK(engine->state().snapshots.back().name == "Final");
    CHECK(rack.runAction("snapshot:pc:2:9") == "ok");
    CHECK(engine->state().snapshots.back().trigger->program == 9);

    rack.runAction("view:rack");
    CHECK_FALSE(rack.snapshotsVisible());
}

TEST_CASE_METHOD(JuceFixture, "Snapshots UI: los controles cumplen el objetivo tactil de cada densidad",
                 "[ui][snapshots][widget]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        auto engine = loadEngine();
        Screen s(*engine, density);
        const int minimum = minTouchTarget(density);
        int checked = 0;
        for (auto* child : s.view.getChildren())
        {
            if (!child->isVisible() || dynamic_cast<juce::Viewport*>(child) != nullptr)
                continue;
            if (dynamic_cast<WsButton*>(child) || dynamic_cast<ConfirmButton*>(child) ||
                dynamic_cast<SwatchButton*>(child) || dynamic_cast<NumberStepper*>(child))
            {
                CHECK(child->getHeight() >= minimum);
                ++checked;
            }
        }
        CHECK(checked >= 14);
        for (int i = 0; i < s.view.rowCount(); ++i)
            for (auto* c : s.view.row(i)->getChildren())
                CHECK(c->getHeight() >= minimum);
    }
}
