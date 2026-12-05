// WS-252 (c): el bus de escucha en la interfaz de escritorio, sobre MockEngine y sin ventanas: el bloque «Escucha
// (auriculares)» de Canales › Dispositivo (Sale por, Punto, Nivel con su medidor, SHOW), el indicador de solo de la
// barra superior (ámbar / rojo, uno y varios canales, a los anchos mínimos de Escritorio y Táctil, claro y oscuro,
// auditoría de solapes y de tamaño táctil), el aviso «Se han quitado los solos…» con su acceso a Canales › Dispositivo
// y la ayuda en pantalla del bloque y de los avisos. Widgets JUCE sin ventana; sin escritorio real, sin dispositivos y
// sin entrada simulada. Nombres de TEST_CASE sólo ASCII.

#include "AlertsProbe.h"
#include "Ws144PatchMenu.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/IoView.h"
#include "backlinedsp/ui/RackBars.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ListenLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/WindowLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
    JuceFixture()
    {
        FontRegistry::instance().ensureLoaded();
    }
};

std::unique_ptr<MockEngine> makeEngine(bool publishListen = true)
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error));
    if (publishListen)
        engine->setListenPublished(true);
    return engine;
}

ListenRequest outputs(std::vector<int> out)
{
    ListenRequest request;
    request.outputs = std::move(out);
    return request;
}

struct Screen
{
    explicit Screen(MockEngine& e, Density d = Density::Normal, ThemeMode mode = ThemeMode::Dark)
        : engine(e), view(e, nullptr)
    {
        view.setStyle(Theme(mode), d);
        view.setSize(1280, 800);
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
    IoView view;
    CommandResult last = CommandResult::Ok;
    juce::String status;
};

struct Shell
{
    explicit Shell(Density density = Density::Normal, ThemeMode mode = ThemeMode::Dark, bool publish = true,
                   int width = 1366, int height = 768)
    {
        engine = makeEngine(publish);
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        o.density = density;
        o.theme = mode;
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(width, height);
        shell->setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
        refresh();
    }
    void refresh()
    {
        now += 100;
        shell->refresh(now);
    }
    /// La lista de avisos (WS-253 a): sus filas y botones salen al abrir la lista.
    alertsprobe::AlertsProbe alerts()
    {
        return alertsprobe::AlertsProbe(*shell);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};

bool overlaps(const juce::Rectangle<int>& a, const juce::Rectangle<int>& b)
{
    return !a.isEmpty() && !b.isEmpty() && a.intersects(b);
}

constexpr Density kDensities[] = {Density::Normal, Density::Touch};
constexpr ThemeMode kThemes[] = {ThemeMode::Dark, ThemeMode::Light};
} // namespace

// ---- Bloque «Escucha (auriculares)»
// ----------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws252c io: an engine without the listen keys shows no listen block",
                 "[ws252c][io][widget]")
{
    auto engine = makeEngine(false);
    Screen s(*engine);
    CHECK_FALSE(s.view.listenBlockVisible());
    CHECK_FALSE(s.view.listenSelect().isVisible());
    CHECK_FALSE(s.view.listenLevelBar().isVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws252c io: the block offers only free outputs and designates through the engine",
                 "[ws252c][io][widget]")
{
    auto engine = makeEngine();
    Screen s(*engine);
    REQUIRE(s.view.listenBlockVisible());
    CHECK(s.view.listenSelect().isVisible());
    CHECK(s.view.listenSelect().text() == "Sin escucha");
    // La fixture usa 1-3 y 5-6: libres 4, 7 y 8. «Sale por» ofrece Sin escucha, Sal 7-8 y las tres sueltas.
    const auto& options = s.view.listenSelect().options();
    REQUIRE(options.size() == 5);
    CHECK(options[0].text == "Sin escucha");
    CHECK(options[1].text == "Sal 7-8");
    CHECK(options[2].text == "Sal 4 (mono)");
    for (const auto& o : options)
        CHECK(o.text.find("Sal 1") == std::string::npos);

    // El menú lo muestra quien lo ejecute (aquí, el de la prueba): elige «Sal 7-8».
    bool opened = false;
    s.view.listenSelect().menuRunner = [&](juce::PopupMenu, std::function<void(int)> done)
    {
        opened = true;
        done(2);
    };
    s.view.listenSelect().onClick();
    CHECK(opened);
    CHECK(s.last == CommandResult::Ok);
    CHECK(engine->state().listen.designated);
    CHECK(engine->state().listen.outputs == std::vector<int>{7, 8});
    CHECK(s.view.listenSelect().text() == "Sal 7-8");

    // Elegir «Sin escucha» la quita.
    s.view.listenSelect().menuRunner = [&](juce::PopupMenu, std::function<void(int)> done) { done(1); };
    s.view.listenSelect().onClick();
    CHECK_FALSE(engine->state().listen.designated);
}

TEST_CASE_METHOD(JuceFixture, "ws252c io: without free outputs the block says why instead of offering a list",
                 "[ws252c][io][widget]")
{
    auto engine = makeEngine();
    // Ningún canal puede quedarse con las salidas libres: se asignan 4, 7 y 8 a canales.
    const auto channels = engine->state().channels;
    REQUIRE(channels.size() >= 3);
    REQUIRE(engine->setPatchOutput(channels[0].id, 4, true) == CommandResult::Ok);
    REQUIRE(engine->setPatchOutput(channels[1].id, 7, true) == CommandResult::Ok);
    REQUIRE(engine->setPatchOutput(channels[1].id, 8, true) == CommandResult::Ok);
    REQUIRE(engine->state().listen.freeOutputs.empty());
    Screen s(*engine);
    CHECK(s.view.listenNoFreeText() == "Sin salidas libres: todas las usa alg\xC3\xBAn canal");
    CHECK_FALSE(s.view.listenSelect().isVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws252c io: the point and the level go through the engine and the level has a meter",
                 "[ws252c][io][widget]")
{
    auto engine = makeEngine();
    REQUIRE(engine->setListen(outputs({7, 8})) == CommandResult::Ok);
    Screen s(*engine);
    CHECK(s.view.listenPointButton(false).isSelected()); // PFL de fábrica
    CHECK_FALSE(s.view.listenPointButton(true).isSelected());
    s.view.listenPointButton(true).onClick();
    CHECK(engine->state().listen.afl);
    CHECK(s.view.listenPointButton(true).isSelected());
    s.view.listenPointButton(false).onClick();
    CHECK_FALSE(engine->state().listen.afl);

    CHECK(s.view.listenLevelBar().valueDb() == -10.0f);
    s.view.listenLevelBar().onValueChanged(-18.0f);
    CHECK(engine->state().listen.levelDb == -18.0f);
    CHECK(s.view.listenLevelBar().valueDb() == -18.0f);

    // Medidor: en silencio sin solos y con el nivel del canal en solo cuando lo hay.
    s.view.tickMeters();
    REQUIRE(s.view.listenLevelBar().meter().has_value());
    CHECK(s.view.listenLevelBar().meter()->peakDb <= -59.0f);
    s.view.chooseListenLevel(0.0f); // sin atenuar: el medidor simulado queda muy por encima del suelo
    const auto channel = engine->state().channels[0].id;
    engine->update(0.5);
    engine->update(1.0);
    REQUIRE(engine->setSolo(channel, true) == CommandResult::Ok);
    engine->update(1.5);
    s.view.tickMeters();
    CHECK(s.view.listenLevelBar().meter()->peakDb > -59.0f);
}

TEST_CASE_METHOD(JuceFixture, "ws252c io: the level bar drags, steps with the keys and resets to minus 10 dB",
                 "[ws252c][io][widget]")
{
    for (const auto d : kDensities)
    {
        ListenLevelBar bar;
        bar.setStyle(Theme(ThemeMode::Dark), d);
        bar.setSize(420, bar.idealHeight());
        // Zona táctil: la pista mide al menos un control de alto.
        CHECK(bar.getHeight() >= metricsFor(d).controlHeight);
        float last = 99.0f;
        int calls = 0;
        bar.onValueChanged = [&](float db)
        {
            last = db;
            ++calls;
        };
        const auto track = bar.trackArea();
        const auto at = [&](float fraction)
        {
            return juce::Point<float>(
                static_cast<float>(track.getX()) + fraction * static_cast<float>(track.getWidth()), 4.0f);
        };
        const auto down = [&](juce::Point<float> p)
        {
            return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), p,
                                    juce::ModifierKeys::leftButtonModifier, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &bar, &bar,
                                    juce::Time::getCurrentTime(), p, juce::Time::getCurrentTime(), 1, false);
        };
        // WS-277 (b): sólo el mando agarra. Antes un toque en el extremo derecho saltaba a +6 dB; ahora un toque en la
        // pista no hace nada, y el mando (en −10 dB) se agarra donde está y se arrastra hasta el extremo.
        bar.mouseDown(down(at(1.0f)));
        CHECK(calls == 0); // la pista no hace nada
        bar.mouseUp(down(at(1.0f)));
        const float thumbFraction = ListenLevelBar::fractionOf(bar.valueDb());
        bar.mouseDown(down(at(thumbFraction)));
        CHECK(calls == 0); // agarrar el mando no cambia el valor
        bar.mouseDrag(down(at(1.0f)));
        CHECK(last == ListenLevelBar::kMaxLevelDb); // el extremo derecho: +6 dB
        bar.mouseDrag(down(at(0.0f)));
        CHECK(last == ListenLevelBar::kMinLevelDb);
        bar.mouseUp(down(at(0.0f)));
        const int before = calls;
        bar.mouseDown(down(at(0.0f)));
        bar.mouseUp(down(at(0.0f)));
        CHECK(calls == before);               // el mismo valor no vuelve a enviarse
        bar.mouseDoubleClick(down(at(0.5f))); // WS-277 (b): en la pista no hace nada (antes: −10 dB)
        CHECK(last == ListenLevelBar::kMinLevelDb);
        CHECK(calls == before);
        bar.mouseDoubleClick(down(at(0.0f))); // sobre el mando: −10 dB
        CHECK(last == ListenLevelBar::kDefaultDb);
        // Teclado (llamada directa al componente, sin entrada simulada del sistema): 1 dB, 0,5 dB con Mayús, Inicio =
        // -10 dB.
        CHECK(bar.keyPressed(juce::KeyPress(juce::KeyPress::upKey)));
        CHECK(last == -9.0f);
        CHECK(bar.keyPressed(juce::KeyPress(juce::KeyPress::downKey, juce::ModifierKeys::shiftModifier, 0)));
        CHECK(last == -9.5f);
        CHECK(bar.keyPressed(juce::KeyPress(juce::KeyPress::homeKey)));
        CHECK(last == ListenLevelBar::kDefaultDb);
        CHECK_FALSE(bar.keyPressed(juce::KeyPress('x')));
        // El 0 dB cae dentro de la pista y el valor se cuantiza a 0,5 dB.
        CHECK(ListenLevelBar::fractionOf(0.0f) > 0.5f);
        CHECK(ListenLevelBar::fractionOf(ListenLevelBar::kMaxLevelDb) == 1.0f);
        bar.setActive(false);
        const int calm = calls;
        bar.mouseDown(down(at(0.8f)));
        CHECK(calls == calm); // sin escucha designada no hay nivel que ajustar
    }
}

TEST_CASE_METHOD(JuceFixture, "ws252c io: with SHOW the output is locked and explained; level and point keep working",
                 "[ws252c][io][widget][show]")
{
    auto engine = makeEngine();
    REQUIRE(engine->setListen(outputs({7, 8})) == CommandResult::Ok);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    Screen s(*engine);
    CHECK(s.view.listenLockedText() ==
          "Modo SHOW: la salida de escucha no se puede cambiar. El nivel, el punto y los solos s\xC3\xAD.");
    // «Sale por» no abre el menú y la orden con salidas se rechaza.
    bool opened = false;
    s.view.listenSelect().menuRunner = [&](juce::PopupMenu, std::function<void(int)>) { opened = true; };
    s.view.listenSelect().onClick();
    CHECK_FALSE(opened);
    CHECK(s.last == CommandResult::Locked);
    s.view.chooseListenOutputs({});
    CHECK(s.last == CommandResult::Locked); // quitarla tampoco
    CHECK(engine->state().listen.outputs == std::vector<int>{7, 8});
    // El punto y el nivel siguen operativos.
    s.view.chooseListenPoint(true);
    CHECK(s.last == CommandResult::Ok);
    CHECK(engine->state().listen.afl);
    s.view.chooseListenLevel(-24.0f);
    CHECK(engine->state().listen.levelDb == -24.0f);
}

TEST_CASE_METHOD(JuceFixture, "ws252c io: the output rows of the listen are marked and take no channel",
                 "[ws252c][io][widget]")
{
    auto engine = makeEngine();
    REQUIRE(engine->setListen(outputs({7, 8})) == CommandResult::Ok);
    Screen s(*engine);
    auto& matrix = s.view.patch().outputs();
    CHECK(matrix.isListenRow(7));
    CHECK(matrix.isListenRow(8));
    CHECK_FALSE(matrix.isListenRow(1));
    const auto before = engine->state().channels;
    s.view.tapOutput(0, 7); // asignar un canal a la salida de la escucha: ni se manda la orden
    CHECK(engine->state().channels == before);
    CHECK(s.status.contains("escucha"));
    CHECK_FALSE(s.view.patch().inputs().isListenRow(7)); // las entradas no se marcan
}

TEST_CASE_METHOD(JuceFixture, "ws252c io: the block is in the three densities and both themes without clipping",
                 "[ws252c][io][widget]")
{
    for (const auto d : kDensities)
        for (const auto theme : kThemes)
        {
            auto engine = makeEngine();
            REQUIRE(engine->setListen(outputs({7, 8})) == CommandResult::Ok);
            Screen s(*engine, d, theme);
            const int ctl = metricsFor(d).controlHeight;
            INFO((d == Density::Touch ? "tactil" : "normal"));
            CHECK(s.view.listenSelect().getHeight() >= ctl);
            CHECK(s.view.listenPointButton(false).getHeight() >= ctl);
            CHECK(s.view.listenPointButton(false).getWidth() >= ctl);
            CHECK(s.view.listenLevelBar().getHeight() >= ctl);
            CHECK_FALSE(overlaps(s.view.listenSelect().getBounds(), s.view.listenPointButton(false).getBounds()));
            CHECK_FALSE(overlaps(s.view.listenPointButton(true).getBounds(), s.view.listenLevelBar().getBounds()));
            // El nivel y el medidor caben en el ancho de la ventana.
            CHECK(s.view.listenLevelBar().getWidth() > 0);
            CHECK(s.view.listenLevelBar().getBounds().getRight() <= 1280);
        }
}

// ---- Indicador de solo de la barra superior
// ---------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws252c bar: the solo indicator is amber on the listen and red on the PA",
                 "[ws252c][bar][widget]")
{
    auto engine = makeEngine();
    RackTopBar bar;
    bar.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    bar.setSize(1500, RackTopBar::preferredHeight(Density::Normal));
    bar.setState(engine->state());
    CHECK_FALSE(bar.soloIndicator().isVisible()); // sin solos no hay indicador

    REQUIRE(engine->setListen(outputs({7, 8})) == CommandResult::Ok);
    const auto first = engine->state().channels[0].id;
    REQUIRE(engine->setSolo(first, true) == CommandResult::Ok);
    bar.setState(engine->state());
    REQUIRE(bar.soloIndicator().isVisible());
    CHECK(bar.soloIndicator().chip().onListen);
    CHECK(bar.soloIndicator().text().startsWith("ESCUCHA"));
    CHECK(bar.soloIndicator().text().contains(juce::String::fromUTF8(engine->state().channels[0].name.c_str())));

    // Una salida que el dispositivo no tiene deja la escucha no disponible: el solo suena en la PA, en rojo.
    REQUIRE(engine->clearListen() == CommandResult::Ok);
    REQUIRE(engine->setSolo(first, true) == CommandResult::Ok);
    bar.setState(engine->state());
    REQUIRE(bar.soloIndicator().isVisible());
    CHECK_FALSE(bar.soloIndicator().chip().onListen);
    CHECK(bar.soloIndicator().text().startsWith("SOLO EN LA PA"));

    // Varios canales: «N canales».
    REQUIRE(engine->setSolo(engine->state().channels[1].id, true) == CommandResult::Ok);
    bar.setState(engine->state());
    CHECK(bar.soloIndicator().text().endsWith("2 canales"));
}

TEST_CASE_METHOD(JuceFixture, "ws252c bar: touching the indicator removes every solo", "[ws252c][bar][widget]")
{
    Shell sh;
    auto& engine = *sh.engine;
    REQUIRE(engine.setSolo(engine.state().channels[0].id, true) == CommandResult::Ok);
    REQUIRE(engine.setSolo(engine.state().channels[1].id, true) == CommandResult::Ok);
    sh.refresh();
    auto& chip = sh.shell->rack().topBar().soloIndicator();
    REQUIRE(chip.isVisible());
    REQUIRE(chip.onClick);
    chip.onClick();
    for (const auto& c : engine.state().channels)
        CHECK_FALSE(c.solo);
    sh.refresh();
    CHECK_FALSE(sh.shell->rack().topBar().soloIndicator().isVisible());
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws252c bar: the indicator is never clipped at the minimum window of Desktop and Touch, in both themes",
    "[ws252c][bar][widget]")
{
    for (const auto density : kDensities)
        for (const auto theme : kThemes)
            for (const bool show : {false, true})
                for (const bool onListen : {true, false})
                    for (const int many : {1, 3})
                    {
                        auto engine = makeEngine();
                        if (onListen)
                            REQUIRE(engine->setListen(outputs({7, 8})) == CommandResult::Ok);
                        for (int i = 0; i < many; ++i)
                            REQUIRE(engine->setSolo(engine->state().channels[static_cast<std::size_t>(i)].id, true) ==
                                    CommandResult::Ok);
                        (void)engine->setShowMode(show);
                        const auto minimum = minimumWindowSize(density);
                        AppShellOptions o;
                        o.animate = false;
                        o.autoRefresh = false;
                        o.density = density;
                        o.theme = theme;
                        AppShell shell(*engine, o);
                        shell.setSize(minimum.width, minimum.height);
                        shell.setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
                        shell.refresh(1000);
                        auto& bar = shell.rack().topBar();
                        INFO((density == Density::Touch ? "tactil " : "normal ")
                             << (theme == ThemeMode::Dark ? "oscuro " : "claro ") << (show ? "SHOW " : "")
                             << (onListen ? "escucha " : "PA ") << many << " canal(es), ventana " << minimum.width);
                        REQUIRE(bar.soloIndicator().isVisible());
                        // El texto entero cabe (nunca se recorta) y la zona pulsable es de un control.
                        CHECK(bar.soloIndicator().contentFits());
                        CHECK(bar.soloArea().getWidth() >= SoloIndicator::kMinWidth);
                        CHECK(bar.soloArea().getHeight() >= layoutFor(density, TextScale::Normal).ctl);
                        CHECK(bar.soloIndicator().isInteractive());
                        // La auditoría de solapes: ninguna pieza visible pisa a otra ni sale de la barra.
                        const auto parts = bar.visibleParts();
                        for (std::size_t i = 0; i < parts.size(); ++i)
                        {
                            CHECK(bar.getLocalBounds().contains(parts[i]));
                            for (std::size_t j = i + 1; j < parts.size(); ++j)
                                CHECK_FALSE(overlaps(parts[i], parts[j]));
                        }
                        // Si algo cede, cede antes el nombre del show que el indicador.
                        CHECK(bar.plan().fits);
                    }
}

TEST_CASE_METHOD(JuceFixture, "ws252c bar: the indicator is a keyboard button with its own accessible name and help",
                 "[ws252c][bar][widget]")
{
    auto engine = makeEngine();
    REQUIRE(engine->setListen(outputs({7, 8})) == CommandResult::Ok);
    REQUIRE(engine->setSolo(engine->state().channels[0].id, true) == CommandResult::Ok);
    RackTopBar bar;
    bar.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    bar.setSize(1500, RackTopBar::preferredHeight(Density::Normal));
    bar.setState(engine->state());
    auto& chip = bar.soloIndicator();
    CHECK(chip.getWantsKeyboardFocus());
    CHECK(chip.isAccessible());
    CHECK(chip.getTitle().startsWith("Escucha:"));
    CHECK(help::idOf(chip) == "topbar.solo-listen");
    CHECK(help::find("topbar.solo-listen") != nullptr);
    CHECK(help::find("topbar.solo-pa") != nullptr);
    REQUIRE(engine->clearListen() == CommandResult::Ok);
    REQUIRE(engine->setSolo(engine->state().channels[0].id, true) == CommandResult::Ok);
    bar.setState(engine->state());
    CHECK(help::idOf(chip) == "topbar.solo-pa");
    CHECK(chip.getTitle().startsWith(juce::String::fromUTF8("Atenci\xC3\xB3n")));
}

// ---- Aviso «Se han quitado los solos…»
// --------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws252c notice: removing the solos shows the persistent notice with its access to Device",
                 "[ws252c][notice][widget]")
{
    Shell sh;
    CommandOutcome o;
    o.type = "notice";
    o.result = CommandResult::NoChange;
    o.errorCode = "solo.cleared";
    o.message = "texto del motor";
    o.level = "warning";
    sh.shell->showOutcome(o);
    sh.refresh();
    REQUIRE(sh.alerts().count() == 1);
    const auto item = sh.alerts().queue().items().at(0);
    CHECK(item.key == "solo.cleared");
    CHECK(item.sticky);
    CHECK(item.text ==
          "Se han quitado los solos: ha cambiado por d\xC3\xB3nde suenan (la salida de escucha o el dispositivo).");
    CHECK_FALSE(sh.shell->alertListOpen()); // nunca se abre sola
    CHECK(sh.alerts().state().look == AlertsLook::Amber);
    REQUIRE(sh.alerts().actionOf("solo.cleared") != nullptr); // abre la lista, como un toque en el indicador
    CHECK(sh.alerts().actionOf("solo.cleared")->getTitle().contains(juce::String::fromUTF8("Dispositivo")));
    CHECK_FALSE(sh.shell->rack().ioVisible());
    sh.alerts().actionOf("solo.cleared")->onClick(); // «Canales › Dispositivo»
    sh.refresh();
    CHECK(sh.shell->rack().ioVisible());
    // WS-253 (a): la lista se cierra al ir al sitio, pero la entrada se queda en el historial (ya vista).
    CHECK_FALSE(sh.shell->alertListOpen());
    CHECK(sh.alerts().count() == 1);
    CHECK(sh.alerts().state().look == AlertsLook::Off);
}

TEST_CASE_METHOD(JuceFixture, "ws252c notice: the same notice twice stays a single list entry",
                 "[ws252c][notice][widget]")
{
    Shell sh;
    CommandOutcome o;
    o.type = "notice";
    o.result = CommandResult::NoChange;
    o.errorCode = "solo.cleared";
    o.level = "warning";
    sh.shell->showOutcome(o);
    sh.shell->showOutcome(o);
    sh.refresh();
    CHECK(sh.alerts().count() == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws252c help: the listen block and the notices have their help text",
                 "[ws252c][help][widget]")
{
    for (const char* id : {"io.listen", "io.listen-output", "io.listen-point", "io.listen-level", "topbar.solo-listen",
                           "topbar.solo-pa", "notice.solo-cleared"})
    {
        INFO(id);
        CHECK(help::find(id) != nullptr);
    }
    auto engine = makeEngine();
    Screen s(*engine);
    CHECK(help::idOf(s.view.listenSelect()) == "io.listen-output");
    CHECK(help::idOf(s.view.listenPointButton(false)) == "io.listen-point");
    CHECK(help::idOf(s.view.listenPointButton(true)) == "io.listen-point");
    CHECK(help::idOf(s.view.listenLevelBar()) == "io.listen-level");
    CHECK(std::string(help::find("io.listen-point")->text).find("PFL") != std::string::npos);
    CHECK(std::string(help::find("io.listen-level")->text).find("Funciona tambi") != std::string::npos);
}

// ---- El menú de salida de la ficha de Canales
// ---------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws252c channels: the output menu marks the listen outputs and does not let a channel take them",
                 "[ws252c][channels][widget]")
{
    auto engine = makeEngine();
    REQUIRE(engine->setListen(outputs({7, 8})) == CommandResult::Ok);
    RackViewOptions options;
    options.animate = false;
    RackView rack(*engine, options);
    rack.setSize(1366, 768);
    rack.showMode(Mode::Channels);
    REQUIRE(rack.channelsVisible());
    auto& view = *rack.channelsView();
    const auto lines = ws144::readMenu(view, false);
    REQUIRE_FALSE(lines.empty());
    int marked = 0;
    for (const auto& line : lines)
    {
        const bool touches = line.text.startsWith("Sal 7") || line.text.startsWith("Sal 8");
        INFO(line.text);
        if (touches && line.text.contains("Escucha"))
        {
            ++marked;
            CHECK_FALSE(line.enabled);
            CHECK_FALSE(view.outputSelect().choose(line.id)); // un menú atenuado no se elige
        }
        else if (line.text.startsWith("Sal 1") || line.text.startsWith("Sal 2"))
            CHECK(line.enabled);
    }
    CHECK(marked >= 3); // Sal 7, Sal 8 y el par Sal 7-8
    // Con la escucha quitada esas salidas vuelven a ser de cualquier canal.
    REQUIRE(engine->clearListen() == CommandResult::Ok);
    for (const auto& line : ws144::readMenu(view, false))
        CHECK_FALSE(line.text.contains("Escucha"));
}
