// WS-103: tecla de disparo y color del snapshot editables desde la pantalla de Snapshots. Widgets JUCE sin ventana
// sobre MockEngine. Las pulsaciones se construyen con juce::KeyPress en código y pasan por el mismo manejador de
// teclado de la vista; nunca se envía entrada al sistema. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/KeyBridge.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/SnapshotsView.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/WindowLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct ScaleGuard
{
    ~ScaleGuard()
    {
        setCurrentTextScale(TextScale::Normal);
    }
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

struct Screen
{
    explicit Screen(MockEngine& e, Density d = Density::Normal, int w = 1280, int h = 720) : engine(e), view(e)
    {
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(w, h);
        engine.setListener([this](const RackChange&) { view.refresh(); });
        view.onResult = [this](CommandResult r, const juce::String& text)
        {
            last = r;
            okText = text;
        };
        view.onStatus = [this](const juce::String& s, NoticeClass) { status = s; };
        view.refresh();
    }
    ~Screen()
    {
        engine.setListener({});
    }
    /// Pulsación construida en código (la misma que entregaría la ventana a la vista con el foco).
    bool press(const juce::KeyPress& key)
    {
        return view.keyPressed(key);
    }
    bool press(const char* chordText)
    {
        const auto chord = parseKeyChord(chordText);
        REQUIRE(chord.has_value());
        return view.keyPressed(keyPressFromChord(*chord));
    }
    MockEngine& engine;
    SnapshotsView view;
    CommandResult last = CommandResult::Ok;
    juce::String okText, status;
};

const std::string& keyOf(const MockEngine& e, std::size_t index)
{
    return e.state().snapshots.at(index).keyTrigger;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws103 widget: the key button shows the key or 'Sin tecla' and enters capture",
                 "[ws103][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.select(1);
    CHECK(s.view.keyButton().text() == "Sin tecla");
    CHECK_FALSE(s.view.keyClearButton().isVisible());
    CHECK(s.view.keyButton().getHeight() >= 44);

    REQUIRE(engine->setSnapshotKeyTrigger(engine->state().snapshots[1].id, "shift+F5") == CommandResult::Ok);
    CHECK(s.view.keyButton().text() == "Tecla: Shift+F5");
    CHECK(s.view.keyClearButton().isVisible());

    s.view.keyButton().onClick(); // el botón entra en captura
    CHECK(s.view.isCapturingKey());
    CHECK(s.view.keyButton().text().contains("Pulsa una tecla"));
    CHECK(s.view.keyMessage().contains("Esc cancela"));
    CHECK(s.view.keyMessage().contains("Retroceso"));
    s.view.keyButton().onClick(); // otro toque sale
    CHECK_FALSE(s.view.isCapturingKey());
}

TEST_CASE_METHOD(JuceFixture, "ws103 widget: capture Esc cancels and Backspace removes the key", "[ws103][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.select(1);
    REQUIRE(engine->setSnapshotKeyTrigger(engine->state().snapshots[1].id, "F9") == CommandResult::Ok);

    s.view.beginKeyCapture();
    REQUIRE(s.view.isCapturingKey());
    CHECK(s.press(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(s.view.isCapturingKey());
    CHECK(keyOf(*engine, 1) == "F9"); // Esc no toca nada

    s.view.beginKeyCapture();
    CHECK(s.press(juce::KeyPress(juce::KeyPress::backspaceKey)));
    CHECK_FALSE(s.view.isCapturingKey());
    CHECK(keyOf(*engine, 1).empty());
    CHECK(s.view.keyButton().text() == "Sin tecla");

    // Fuera de la captura la vista no se queda con ninguna tecla (que la sigan atendiendo la shell y el foco).
    CHECK_FALSE(s.press(juce::KeyPress(juce::KeyPress::F5Key)));
}

TEST_CASE_METHOD(JuceFixture, "ws103 widget: a pressed key is saved as setKeyTrigger and shown", "[ws103][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.select(2);
    s.view.beginKeyCapture();
    CHECK(s.press(juce::KeyPress(juce::KeyPress::F7Key)));
    CHECK_FALSE(s.view.isCapturingKey());
    CHECK(s.last == CommandResult::Ok);
    CHECK(s.okText.contains("F7"));
    CHECK(keyOf(*engine, 2) == "F7");
    CHECK(s.view.keyButton().text() == "Tecla: F7");

    // Combinación con Ctrl y letra: se guarda en forma canónica y la lista de la fila la muestra.
    s.view.beginKeyCapture();
    CHECK(s.press("ctrl+M"));
    CHECK(keyOf(*engine, 2) == "ctrl+M");
#if defined(__APPLE__)
    // En macOS «primary» (ctrl+ canónico) es Cmd, y la etiqueta lo dice; lo guardado sigue siendo «ctrl+M».
    CHECK(s.view.keyButton().text() == "Tecla: Cmd+M");
#else
    CHECK(s.view.keyButton().text() == "Tecla: Ctrl+M");
#endif

    // Quitar tecla.
    s.view.keyClearButton().onClick();
    CHECK(keyOf(*engine, 2).empty());
}

TEST_CASE_METHOD(JuceFixture, "ws103 widget: a reserved key is refused with the reason and capture goes on",
                 "[ws103][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.select(1);
    s.view.beginKeyCapture();
    for (const char* reserved : {"3", "PageDown", "ctrl+K", "ctrl+Space", "Left"})
    {
        INFO(reserved);
        CHECK(s.press(reserved)); // se consume: no llega a la shell
        CHECK(s.view.isCapturingKey());
        CHECK(s.view.keyMessage().contains("reservada"));
        CHECK(s.status.contains("reservada"));
        CHECK(keyOf(*engine, 1).empty());
    }
    CHECK(s.press("F8")); // luego una válida sí se asigna
    CHECK(keyOf(*engine, 1) == "F8");
    CHECK_FALSE(s.view.isCapturingKey());
}

TEST_CASE_METHOD(JuceFixture, "ws103 widget: a key used by another snapshot asks before reassigning", "[ws103][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    REQUIRE(engine->setSnapshotKeyTrigger(engine->state().snapshots[0].id, "F5") == CommandResult::Ok);
    const auto firstName = engine->state().snapshots[0].name;
    s.view.select(2);

    // Cancelar deja todo como estaba.
    s.view.beginKeyCapture();
    s.press("F5");
    REQUIRE(s.view.hasKeyConflict());
    CHECK_FALSE(s.view.isCapturingKey());
    CHECK(s.view.keyMessage().startsWith("Ya la usa 1 "));
    CHECK(s.view.keyMessage().contains(juce::String(firstName)));
    CHECK(s.view.keyMessage().contains("reasignar"));
    CHECK(s.view.keyReassignButton().isVisible());
    CHECK(s.view.keyCancelButton().isVisible());
    CHECK_FALSE(s.view.keyButton().isVisible());
    CHECK(keyOf(*engine, 0) == "F5");
    CHECK(keyOf(*engine, 2).empty());
    s.view.keyCancelButton().onClick();
    CHECK_FALSE(s.view.hasKeyConflict());
    CHECK(keyOf(*engine, 0) == "F5");
    CHECK(keyOf(*engine, 2).empty());
    CHECK(s.view.keyButton().isVisible());

    // Confirmar la quita del otro y la pone en este.
    s.view.beginKeyCapture();
    s.press("F5");
    REQUIRE(s.view.hasKeyConflict());
    s.view.keyReassignButton().onClick();
    CHECK_FALSE(s.view.hasKeyConflict());
    CHECK(keyOf(*engine, 0).empty());
    CHECK(keyOf(*engine, 2) == "F5");
    CHECK(s.okText.contains("reasignada"));

    // Cambiar de snapshot descarta un conflicto pendiente.
    s.view.select(1);
    s.view.beginKeyCapture();
    s.press("F5");
    REQUIRE(s.view.hasKeyConflict());
    s.view.select(0);
    CHECK_FALSE(s.view.hasKeyConflict());
    CHECK(keyOf(*engine, 2) == "F5");
}

TEST_CASE_METHOD(JuceFixture, "ws103 widget: SHOW blocks the key edit and keeps colour and Program Change",
                 "[ws103][widget][show]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.select(1);
    REQUIRE(engine->setSnapshotKeyTrigger(engine->state().snapshots[1].id, "F6") == CommandResult::Ok);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);

    s.view.beginKeyCapture();
    CHECK(s.last == CommandResult::Locked);
    CHECK_FALSE(s.view.isCapturingKey());
    CHECK(s.view.keyMessage().contains("SHOW"));

    s.last = CommandResult::Ok;
    s.view.keyClearButton().onClick();
    CHECK(s.last == CommandResult::Locked);
    CHECK(keyOf(*engine, 1) == "F6");
    CHECK(engine->setSnapshotKeyTrigger(engine->state().snapshots[1].id, "F7") == CommandResult::Locked);

    // El color y el Program Change siguen siendo operativos (política vigente de WS-036).
    s.view.setColourIndex(3);
    CHECK(s.last == CommandResult::Ok);
    CHECK(engine->state().snapshots[1].colourArgb == kSnapshotColours[3]);

    // Una captura abierta se cierra sola al entrar en SHOW.
    REQUIRE(engine->setShowMode(false) == CommandResult::Ok);
    s.view.beginKeyCapture();
    REQUIRE(s.view.isCapturingKey());
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    CHECK_FALSE(s.view.isCapturingKey());
}

TEST_CASE_METHOD(JuceFixture, "ws103 widget: Touch shows the key but has no capture and explains why",
                 "[ws103][widget][touch]")
{
    auto engine = loadEngine();
    Screen s(*engine, Density::Touch, 1024, 640);
    s.view.select(1);
    REQUIRE(engine->setSnapshotKeyTrigger(engine->state().snapshots[1].id, "F6") == CommandResult::Ok);
    s.view.resized();

    CHECK_FALSE(s.view.keyCaptureAvailable());
    CHECK(s.view.keyButton().text() == "Tecla: F6"); // el valor se ve
    CHECK(s.view.keyButton().getTitle().contains("teclado f"));
    CHECK(s.view.keyMessage().contains("teclado"));
    s.view.keyButton().onClick();
    CHECK_FALSE(s.view.isCapturingKey());
    CHECK(s.status.contains("teclado"));
    CHECK(keyOf(*engine, 1) == "F6");

    // Los controles táctiles miden al menos 56 px y el color sí se edita.
    if (s.view.keyButton().isVisible())
        CHECK(s.view.keyButton().getHeight() >= 56);
    CHECK(s.view.noColourButton().getHeight() >= 56);
    s.view.setColourIndex(2);
    CHECK(engine->state().snapshots[1].colourArgb == kSnapshotColours[2]);
}

TEST_CASE_METHOD(JuceFixture, "ws103 widget: 'Sin color' removes the colour and the swatches set it again",
                 "[ws103][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.select(1);
    s.view.setColourIndex(4);
    CHECK(engine->state().snapshots[1].colourArgb == kSnapshotColours[4]);
    CHECK_FALSE(s.view.noColourButton().isSelected());

    s.view.noColourButton().onClick();
    CHECK(s.last == CommandResult::Ok);
    CHECK(engine->state().snapshots[1].colourArgb == 0);
    CHECK(s.view.noColourButton().isSelected());

    s.view.noColourButton().onClick(); // ya sin color: no hay cambio
    CHECK(s.last == CommandResult::NoChange);
    s.view.setColourIndex(0);
    CHECK(engine->state().snapshots[1].colourArgb == kSnapshotColours[0]);
    CHECK_FALSE(s.view.noColourButton().isSelected());
}

TEST_CASE_METHOD(JuceFixture, "ws103 widget: the Rack actions drive the same capture used by the screenshots",
                 "[ws103][widget]")
{
    auto engine = loadEngine();
    RackViewOptions options;
    options.animate = false;
    RackView rack(*engine, options);
    rack.setSize(1500, 800);
    CHECK(rack.runAction("snapshot:select:2").substr(0, 2) == "ok");
    CHECK(rack.runAction("snapshot:keyopen") == "ok");
    CHECK(rack.runAction("snapshot:key:F11") == "ok");
    CHECK(keyOf(*engine, 1) == "F11");
    CHECK(rack.runAction("snapshot:key:nadie") == "tecla desconocida");
    CHECK(rack.runAction("snapshot:nocolour") == "ok");
    CHECK(engine->state().snapshots[1].colourArgb == 0);
    CHECK(rack.runAction("snapshot:keyclear") == "ok");
    CHECK(keyOf(*engine, 1).empty());
}

namespace
{
struct Placed
{
    juce::String text;
    juce::Rectangle<int> area;
    bool fits;
};

std::string audit(SnapshotsView& view)
{
    // Los botones de las filas de la lista viven en un Viewport: se auditan sólo los del panel de detalle.
    std::vector<Placed> all;
    for (auto* child : view.getChildren())
        if (child->isVisible() && dynamic_cast<juce::Viewport*>(child) == nullptr)
        {
            if (auto* b = dynamic_cast<WsButton*>(child))
            {
                const auto font = b->theme().uiFont(b->density(), b->isSelected());
                const int need = juce::GlyphArrangement::getStringWidthInt(font, b->text()) + 2 * spacing::s;
                all.push_back({b->text(), b->getBounds(), b->text().isEmpty() || need <= b->getWidth()});
            }
            else if (auto* sw = dynamic_cast<SwatchButton*>(child))
                all.push_back({"muestra", sw->getBounds(), true});
            else if (auto* st = dynamic_cast<NumberStepper*>(child))
                all.push_back({"selector", st->getBounds(), true});
            else if (auto* cb = dynamic_cast<ConfirmButton*>(child))
                all.push_back({"confirmar", cb->getBounds(), true});
        }
    std::string problems;
    const auto inside = view.getLocalBounds();
    for (std::size_t i = 0; i < all.size(); ++i)
    {
        if (!inside.contains(all[i].area))
            problems += "fuera de la vista '" + all[i].text.toStdString() + "'\n";
        if (!all[i].fits)
            problems += "texto cortado '" + all[i].text.toStdString() + "'\n";
        for (std::size_t j = i + 1; j < all.size(); ++j)
        {
            const auto inter = all[i].area.getIntersection(all[j].area);
            if (!inter.isEmpty() && inter.getWidth() > 1 && inter.getHeight() > 1)
                problems += "solape '" + all[i].text.toStdString() + "' con '" + all[j].text.toStdString() + "'\n";
        }
    }
    return problems;
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws103 audit: the detail panel has no overlaps or clipped texts, Normal and Touch x 3 text scales",
                 "[ws103][widget][audit]")
{
    ScaleGuard guard;
    int states = 0;
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const auto minimum = minimumWindowSize(density);
        // La ventana mínima y el tamaño de referencia de la tableta/portátil (el de las capturas).
        const std::vector<std::pair<int, int>> sizes{
            {minimum.width, minimum.height}, density == Density::Touch ? std::pair{1024, 640} : std::pair{1280, 720}};
        for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
            for (const auto& size : sizes)
            {
                setCurrentTextScale(scale);
                auto engine = loadEngine();
                REQUIRE(engine->setSnapshotKeyTrigger(engine->state().snapshots[0].id, "F5") == CommandResult::Ok);
                Screen s(*engine, density, size.first, size.second);
                s.view.select(1);
                for (int state = 0; state < 4; ++state)
                {
                    INFO("densidad " << (density == Density::Touch ? "tactil" : "normal") << " escala "
                                     << static_cast<int>(scale) << " estado " << state);
                    if (state == 1 && s.view.keyCaptureAvailable())
                        s.view.beginKeyCapture();
                    if (state == 2 && s.view.keyCaptureAvailable())
                        s.press("3"); // rechazo con motivo, sigue capturando
                    if (state == 3 && s.view.keyCaptureAvailable())
                        s.press("F5"); // conflicto con el 1
                    s.view.resized();
                    const auto problems = audit(s.view);
                    INFO(problems);
                    CHECK(problems.empty());
                    ++states;
                }
            }
    }
    CHECK(states == 48);
}
