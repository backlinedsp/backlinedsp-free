// WS-081: "Qué cambiará" y "Cambios desde el recall" en la pantalla de snapshots, chip de la barra superior y vista
// previa en el Rack, con widgets JUCE sin ventana sobre el motor simulado. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/SnapshotsView.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/SnapshotDiffLogic.h"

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
    // Estado conocido: el activo aplicado tal cual, sin restos del fixture.
    REQUIRE(engine->recallSnapshot(engine->state().snapshots[0].id) == CommandResult::Ok);
    return engine;
}

struct Screen
{
    explicit Screen(MockEngine& e, Density d = Density::Normal, int w = 1280, int h = 720) : engine(e), view(e)
    {
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(w, h);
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

bool inside(const juce::Rectangle<int>& inner, const juce::Rectangle<int>& outer)
{
    return outer.contains(inner);
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws081 widget: otro snapshot muestra Que cambiara y el boton Recall lleva el conteo",
                 "[ws081][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.select(2);
    const auto expected = diffAgainstSnapshot(engine->state(), 2);
    REQUIRE(expected.total > 0);
    CHECK_FALSE(s.view.selectedIsActive());
    CHECK(s.view.diff() == expected);
    CHECK(s.view.diffHeading().startsWith(juce::String::fromUTF8("Qu\xc3\xa9 cambiar\xc3\xa1 (")));
    CHECK(s.view.diffHeading().contains("(" + juce::String(expected.total) + ")"));
    CHECK(s.view.recallButton().text() == juce::String(recallButtonText(expected.total)));
    CHECK(s.view.recallButton().text().contains("cambios"));
    // Seleccionar no aplica nada.
    CHECK(engine->state().activeSnapshotIndex == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws081 widget: tras el recall no quedan cambios y el boton vuelve a Recall",
                 "[ws081][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.select(2);
    REQUIRE_FALSE(s.view.diff().empty());
    s.view.recallSelected();
    CHECK(engine->state().activeSnapshotIndex == 2);
    CHECK(s.view.selectedIsActive());
    CHECK(s.view.diff().empty());
    CHECK(s.view.recallButton().text() == "Recall");
    CHECK(s.view.diffHeading() == juce::String("Sin cambios desde el recall"));
}

TEST_CASE_METHOD(JuceFixture, "ws081 widget: cambios desde el recall y Actualizar con estos cambios", "[ws081][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.select(0);
    REQUIRE(s.view.selectedIsActive());
    REQUIRE(s.view.diff().empty());
    CHECK(s.view.updateButton().text() == "Actualizar");

    // En directo: se toca un mute y un trim.
    const auto ch0 = engine->state().channels[0].id;
    const auto ch1 = engine->state().channels[1].id;
    REQUIRE(engine->setMute(ch0, !engine->state().channels[0].mute) == CommandResult::Ok);
    REQUIRE(engine->setTrimDb(ch1, engine->state().channels[1].gainDb + 3.0f) == CommandResult::Ok);
    CHECK(s.view.diff().total == 2);
    CHECK(s.view.diffHeading().startsWith("Cambios desde el recall (2)"));
    CHECK(s.view.updateButton().text() == "Actualizar con estos cambios");
    CHECK(s.view.recallButton().text() == "Recall (2 cambios)");

    // Actualizar guarda esos cambios en el snapshot: la lista vuelve a vacío.
    s.view.updateSelected();
    CHECK(s.last == CommandResult::Ok);
    CHECK(s.view.diff().empty());
    CHECK(s.view.updateButton().text() == "Actualizar");
}

TEST_CASE_METHOD(JuceFixture, "ws081 widget: Mostrar todo despliega el detalle y se puede plegar", "[ws081][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.select(2); // el snapshot 3 cambia el trim de todos los canales: hay detalle
    REQUIRE(s.view.diff().trims > 0);
    CHECK(s.view.showAllButton().isVisible());
    CHECK(s.view.showAllButton().text() == "Mostrar todo");
    CHECK_FALSE(s.view.showAll());
    s.view.showAllButton().onClick();
    CHECK(s.view.showAll());
    CHECK(s.view.showAllButton().text() == "Mostrar menos");
    s.view.showAllButton().onClick();
    CHECK_FALSE(s.view.showAll());

    // Sin cambios no hay nada que desplegar.
    s.view.select(0);
    CHECK_FALSE(s.view.showAllButton().isVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws081 widget: botones dentro del panel y con objetivo tactil en Normal y Tactil",
                 "[ws081][widget][touch]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        auto engine = loadEngine();
        Screen s(*engine, density, 1024, 640);
        s.view.select(2);
        const int minTarget = density == Density::Touch ? 56 : 44;
        const auto panel = s.view.getLocalBounds();
        for (auto* b : {&s.view.recallButton(), &s.view.updateButton()})
        {
            CHECK(b->getHeight() >= minTarget);
            CHECK(inside(b->getBounds(), panel));
        }
        CHECK(s.view.recallButton().getWidth() >= s.view.recallButton().idealWidth());
        CHECK(s.view.updateButton().getWidth() >= s.view.updateButton().idealWidth());
        // Recall y Actualizar no se pisan.
        CHECK_FALSE(s.view.recallButton().getBounds().intersects(s.view.updateButton().getBounds()));
        CHECK_FALSE(s.view.deleteButton().getBounds().intersects(s.view.updateButton().getBounds()));
        CHECK_FALSE(s.view.deleteButton().getBounds().intersects(s.view.recallButton().getBounds()));
        CHECK(inside(s.view.deleteButton().getBounds(), panel));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws081 widget: en modo SHOW los cambios se siguen viendo (es lectura)",
                 "[ws081][widget][show]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    s.view.select(2);
    CHECK_FALSE(s.view.diff().empty());
    CHECK(s.view.diffHeading().startsWith(juce::String::fromUTF8("Qu\xc3\xa9 cambiar\xc3\xa1")));
    // El recall sigue operativo en SHOW (es la acción de directo) y el conteo se mantiene hasta aplicarlo.
    s.view.recallSelected();
    CHECK(s.last == CommandResult::Ok);
    CHECK(engine->state().activeSnapshotIndex == 2);
}

TEST_CASE_METHOD(JuceFixture, "ws081 widget: la barra superior lleva el chip con los cambios del siguiente",
                 "[ws081][widget][topbar]")
{
    auto engine = loadEngine();
    RackView rack(*engine, {Density::Normal, ThemeMode::Dark, false});
    rack.setSize(1280, rack.idealHeight(5));
    const auto expected = diffAgainstSnapshot(engine->state(), 1).total;
    REQUIRE(expected > 0);
    CHECK(rack.topBar().nextChanges() == expected);

    // Un cambio en directo mueve el conteo sin tocar el snapshot.
    const auto before = rack.topBar().nextChanges();
    REQUIRE(engine->setMute(engine->state().channels[0].id, !engine->state().channels[0].mute) == CommandResult::Ok);
    CHECK(rack.topBar().nextChanges() != before);

    // En el último no hay siguiente: sin chip.
    REQUIRE(engine->recallSnapshot(engine->state().snapshots[2].id) == CommandResult::Ok);
    CHECK(rack.topBar().nextChanges() == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws081 widget: mantener el siguiente marca lo que cambiaria y soltar lo quita",
                 "[ws081][widget][preview]")
{
    auto engine = loadEngine();
    RackView rack(*engine, {Density::Normal, ThemeMode::Dark, false});
    rack.setSize(1280, rack.idealHeight(5));
    const int activeBefore = engine->state().activeSnapshotIndex;
    const auto diff = diffAgainstSnapshot(engine->state(), activeBefore + 1);
    REQUIRE(diff.trims > 0);

    // Pulsación larga del botón ▶ (lo que dispara WsButton tras 500 ms).
    REQUIRE(static_cast<bool>(rack.topBar().nextButton().onLongPress));
    rack.topBar().nextButton().onLongPress();
    CHECK(rack.previewing());
    int marked = 0;
    for (int i = 0; i < rack.columnCount(); ++i)
        if (rack.column(i)->preview().trim)
            ++marked;
    CHECK(marked == diff.trims);
    // No aplica nada.
    CHECK(engine->state().activeSnapshotIndex == activeBefore);

    // Soltar quita las marcas.
    rack.topBar().nextButton().onLongPressEnd();
    CHECK_FALSE(rack.previewing());
    for (int i = 0; i < rack.columnCount(); ++i)
        CHECK_FALSE(rack.column(i)->preview().any());
    CHECK(engine->state().activeSnapshotIndex == activeBefore);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws081 widget: el raton encima del siguiente tambien marca y el toque corto sigue dando el paso",
                 "[ws081][widget][preview]")
{
    auto engine = loadEngine();
    RackView rack(*engine, {Density::Normal, ThemeMode::Dark, false});
    rack.setSize(1280, rack.idealHeight(5));

    rack.topBar().nextButton().onHover(true);
    CHECK(rack.previewing());
    rack.topBar().nextButton().onHover(false);
    CHECK_FALSE(rack.previewing());

    // Pulsación larga + ratón encima: al soltar el dedo sigue la vista previa hasta que sale el ratón.
    rack.topBar().nextButton().onHover(true);
    rack.topBar().nextButton().onLongPress();
    rack.topBar().nextButton().onLongPressEnd();
    CHECK(rack.previewing());
    rack.topBar().nextButton().onHover(false);
    CHECK_FALSE(rack.previewing());

    // El toque corto (onClick) da el paso y limpia cualquier marca.
    rack.topBar().nextButton().onClick();
    CHECK(engine->state().activeSnapshotIndex == 1);
    CHECK_FALSE(rack.previewing());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws081 widget: la vista previa se recalcula si el estado vivo cambia mientras se mantiene",
                 "[ws081][widget][preview]")
{
    auto engine = loadEngine();
    RackView rack(*engine, {Density::Normal, ThemeMode::Dark, false});
    rack.setSize(1280, rack.idealHeight(5));
    rack.previewSnapshot(+1, true);
    REQUIRE(rack.previewing());

    // Se iguala el trim del primer canal al del siguiente: su marca desaparece.
    const auto& st = engine->state();
    const auto target = st.snapshots[1].values.channels[0].gainDb;
    REQUIRE(rack.column(0)->preview().trim);
    REQUIRE(engine->setTrimDb(st.channels[0].id, target) == CommandResult::Ok);
    CHECK_FALSE(rack.column(0)->preview().trim);

    rack.previewSnapshot(+1, false);
    CHECK_FALSE(rack.previewing());
    // Sin siguiente no hay nada que marcar.
    REQUIRE(engine->recallSnapshot(st.snapshots[2].id) == CommandResult::Ok);
    rack.previewSnapshot(+1, true);
    for (int i = 0; i < rack.columnCount(); ++i)
        CHECK_FALSE(rack.column(i)->preview().any());
}

TEST_CASE_METHOD(JuceFixture, "ws081 widget: los disparadores se pliegan solos si la lista de cambios no tiene sitio",
                 "[ws081][widget][touch]")
{
    auto engine = loadEngine();
    // Tactil a 1024 x 640: con los disparadores abiertos la lista se quedaria sin lineas.
    Screen touch(*engine, Density::Touch, 1024, 640);
    touch.view.select(2);
    CHECK_FALSE(touch.view.triggersOpen());
    CHECK_FALSE(touch.view.triggersToggle().text().isEmpty());
    // La lista de cambios tiene sitio para varias lineas (al menos cuatro de texto).
    CHECK(touch.view.diffListHeight() >= 4 * (metricsFor(Density::Touch).fontHeight + 12));
    // El usuario puede abrirlos (y la lista se aprieta) y volver a cerrarlos.
    touch.view.setTriggersOpen(true);
    CHECK(touch.view.triggersOpen());
    touch.view.setTriggersOpen(false);
    CHECK_FALSE(touch.view.triggersOpen());

    // Normal a 1280 x 720: hay sitio de sobra y se muestran abiertos.
    Screen normal(*engine, Density::Normal, 1280, 720);
    normal.view.select(2);
    CHECK(normal.view.triggersOpen());
    CHECK(normal.view.diffListHeight() >= 4 * (metricsFor(Density::Normal).fontHeight + 12));
}
