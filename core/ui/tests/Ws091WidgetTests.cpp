// WS-091: barras superior e inferior del Rack y barra de la pantalla de plugin en el sistema v2. Widgets JUCE sin
// ventana sobre MockEngine: sin escritorio real, sin dispositivos y sin entrada simulada (los toques son las mismas
// llamadas que hacen los widgets). Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "AlertsProbe.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/StripLayout.h"
#include "backlinedsp/ui/rack/WindowLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <vector>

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
    ~JuceFixture()
    {
        setCurrentTextScale(TextScale::Normal);
    }
};

std::unique_ptr<MockEngine> makeEngine(EditionLimits limits = kReferenceLimits,
                                       MockScenario scenario = MockScenario::Demo)
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, scenario, limits, engine, error));
    return engine;
}

/// Ningún rectángulo se corta con otro ni se sale de la barra. Devuelve los problemas, vacío si todo bien.
std::string audit(const std::vector<juce::Rectangle<int>>& parts, juce::Rectangle<int> bar)
{
    std::string problems;
    for (std::size_t i = 0; i < parts.size(); ++i)
    {
        if (!bar.contains(parts[i]))
            problems += "parte " + std::to_string(i) + " fuera de la barra\n";
        for (std::size_t j = i + 1; j < parts.size(); ++j)
            if (!parts[i].getIntersection(parts[j]).isEmpty())
                problems += "parte " + std::to_string(i) + " solapa con " + std::to_string(j) + "\n";
    }
    return problems;
}

constexpr TextScale kScales[] = {TextScale::Normal, TextScale::Large, TextScale::XLarge};
constexpr int kWidths[] = {860, 1024, 1366, 1920};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws091 widget: both bars and the plugin screen bar are ctl + 2 barPad high",
                 "[ws091][widgets][bars]")
{
    for (const auto scale : kScales)
    {
        setCurrentTextScale(scale);
        for (const auto d : {Density::Compact, Density::Normal, Density::Touch})
        {
            const auto m = layoutFor(d, scale);
            INFO(densityName(d) << " texto " << static_cast<int>(scale));
            CHECK(RackTopBar::preferredHeight(d) == m.ctl + 2 * m.barPad);
            CHECK(RackModeBar::preferredHeight(d) == m.ctl + 2 * m.barPad);
            CHECK(PluginScreen::headerHeight(d) == m.ctl + 2 * m.barPad);
        }
    }
    setCurrentTextScale(TextScale::Normal);
    CHECK(RackTopBar::preferredHeight(Density::Normal) == 60);
    CHECK(RackModeBar::preferredHeight(Density::Normal) == 60);
    CHECK(RackTopBar::preferredHeight(Density::Touch) == 72);
}

TEST_CASE_METHOD(JuceFixture, "ws091 widget: the top bar never overlaps at 4 widths, 3 text sizes and 2 densities",
                 "[ws091][widgets][bars][topbar]")
{
    auto engine = makeEngine();
    int audited = 0;
    for (const bool show : {false, true})
    {
        if (show)
            REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
        for (const auto scale : kScales)
        {
            setCurrentTextScale(scale);
            for (const auto d : {Density::Normal, Density::Touch})
                for (const int width : kWidths)
                {
                    RackTopBar bar;
                    bar.setStyle(Theme(ThemeMode::Dark), d);
                    bar.setSize(width, RackTopBar::preferredHeight(d));
                    bar.setState(engine->state());
                    INFO("show=" << show << " " << densityName(d) << " texto " << static_cast<int>(scale) << " ancho "
                                 << width);
                    // WS-253 (ronda 6, N10): el mínimo REAL de la ventana es el de su densidad Y su tamaño de letra
                    // (`minimumWindowSizeFor`). A un ancho igual o mayor, la barra cabe y no se solapa nada (la
                    // exigencia completa, también con la letra XL y SHOW). Sólo Táctil con letra XL por debajo de su
                    // mínimo real (860 px, que la ventana no alcanza) queda exento de «cabe todo»: ahí se exige que
                    // nada se solape si todo cabe y, si no cabe, que lo de la derecha no se pise ni se salga de la
                    // barra. Los demás casos siguen con la exigencia completa incluso por debajo de su mínimo.
                    const bool belowRealMinimum = d == Density::Touch && scale == TextScale::XLarge &&
                                                  width < minimumWindowSizeFor(d, scale).width;
                    if (!belowRealMinimum)
                        CHECK(bar.plan().fits);
                    const auto problems = audit(bar.visibleParts(), bar.getLocalBounds());
                    if (!belowRealMinimum || bar.plan().fits)
                        CHECK(problems.empty());
                    else
                    {
                        // WS-253 (a), ronda 4: por debajo del mínimo real de la ventana (que no existe) el indicador de
                        // cortes y avisos, SIEMPRE presente, ya no deja sitio para todo: lo que sí se exige es que lo
                        // de la derecha (el indicador, SHOW y PÁNICO) no se pise ni se salga de la barra.
                        const auto right = std::vector<juce::Rectangle<int>>{
                            bar.cutsArea(), bar.showSwitch().getBounds(), bar.panicButton().getBounds()};
                        for (std::size_t i = 0; i < right.size(); ++i)
                        {
                            CHECK(bar.getLocalBounds().contains(right[i]));
                            for (std::size_t j = i + 1; j < right.size(); ++j)
                                CHECK_FALSE(right[i].intersects(right[j]));
                        }
                    }
                    // SHOW y PANICO siguen siendo objetivos tactiles y no se encogen.
                    CHECK(bar.showSwitch().getHeight() >= minTouchTarget(d));
                    CHECK(bar.showSwitch().getWidth() >= minTouchTarget(d));
                    CHECK(bar.panicButton().getHeight() >= minTouchTarget(d));
                    CHECK(bar.panicButton().getWidth() >= std::max(3 * minTouchTarget(d), 1));
                    CHECK(bar.prevButton().getWidth() >= minTouchTarget(d));
                    CHECK(bar.snapshotBlock().getHeight() >= minTouchTarget(d));
                    ++audited;
                }
        }
    }
    CHECK(audited == 48);

    // WS-253 (ronda 6, N10): a la ventana MÍNIMA REAL de cada letra (la letra XL pide más ancho que la normal) la barra
    // cabe entera, con la exigencia completa y sin excepción, con y sin SHOW, a las tres densidades.
    int atMinimum = 0;
    for (const bool show : {false, true})
    {
        REQUIRE(engine->setShowMode(show) == CommandResult::Ok);
        for (const auto scale : kScales)
        {
            setCurrentTextScale(scale);
            for (const auto d : {Density::Compact, Density::Normal, Density::Touch})
                for (const int cues : {1, 8, 88, 888}) // cue activo de 1, 1, 2 y 3 cifras (ronda 6b)
                {
                    const int width = minimumWindowSizeFor(d, scale).width;
                    auto st = engine->state();
                    const auto first = st.snapshots.at(0);
                    st.snapshots.assign(static_cast<std::size_t>(cues), first);
                    st.activeSnapshotIndex = cues - 1;
                    RackTopBar bar;
                    bar.setStyle(Theme(ThemeMode::Dark), d);
                    bar.setSize(width, RackTopBar::preferredHeight(d));
                    bar.setState(st);
                    INFO("show=" << show << " " << densityName(d) << " texto " << static_cast<int>(scale) << " cue "
                                 << cues << " ventana minima " << width);
                    CHECK(bar.plan().fits);
                    CHECK(audit(bar.visibleParts(), bar.getLocalBounds()).empty());
                    ++atMinimum;
                }
        }
    }
    setCurrentTextScale(TextScale::Normal);
    CHECK(atMinimum == 72);
}

TEST_CASE_METHOD(JuceFixture, "ws091 widget: a narrow top bar cuts name, status, next and snapshot name in that order",
                 "[ws091][widgets][bars][topbar]")
{
    auto engine = makeEngine();
    const auto d = Density::Normal;
    int previous = 0;
    bool seen[7] = {}; // WS-253 (ronda 4): TightGaps (5) y TighterGaps (6) existen; aquí se exigen los cinco de siempre
    for (int width = 1920; width >= 520; width -= 4)
    {
        RackTopBar bar;
        bar.setStyle(Theme(ThemeMode::Dark), d);
        bar.setSize(width, RackTopBar::preferredHeight(d));
        bar.setState(engine->state());
        const int level = static_cast<int>(bar.level());
        CHECK(level >= previous);
        previous = level;
        seen[level] = true;
        // Lo que cada nivel dice que se corta, de verdad no ocupa sitio.
        if (level >= 1)
            CHECK(bar.titleGeometry().name.isEmpty());
        if (level >= 2) // WS-253 (ronda 4): kHz, búfer y CPU se fueron; el indicador de cortes y avisos nunca se va
            CHECK(bar.statusArea() == bar.cutsArea());
        if (level >= 3)
            CHECK(bar.plan().chip.empty());
        // SHOW y el pánico siguen donde estaban.
        CHECK(bar.panicButton().getRight() <= width);
        CHECK(bar.showSwitch().getRight() < bar.panicButton().getX());
    }
    for (int level = 0; level < 5; ++level)
        CHECK(seen[level]);
}

TEST_CASE_METHOD(JuceFixture, "ws091 widget: a 1920 bar shows everything and 860 keeps the snapshot number",
                 "[ws091][widgets][bars][topbar]")
{
    auto engine = makeEngine();
    RackTopBar wide;
    wide.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    wide.setSize(1920, RackTopBar::preferredHeight(Density::Normal));
    wide.setState(engine->state());
    CHECK(wide.level() == TopBarLevel::Full);
    CHECK_FALSE(wide.titleGeometry().name.isEmpty());
    CHECK_FALSE(wide.statusArea().isEmpty());
    const auto& c = wide.snapshotBlock().content();
    CHECK(c.name.contains(juce::String::fromUTF8("\xc2\xb7")));
    CHECK(c.next.startsWith("sig.:"));

    RackTopBar narrow;
    narrow.setStyle(Theme(ThemeMode::Dark), Density::Touch);
    narrow.setSize(860, RackTopBar::preferredHeight(Density::Touch));
    narrow.setState(engine->state());
    CHECK(narrow.level() >= TopBarLevel::NoShowName);
    CHECK_FALSE(narrow.snapshotBlock().getBounds().isEmpty());
    // El número del snapshot sigue ahí aunque se recorte el nombre.
    CHECK(narrow.snapshotBlock().content().number.isNotEmpty());
}

TEST_CASE_METHOD(JuceFixture, "ws091 widget: the status shows rate, buffer and CPU and the cuts counter (WS-153 c)",
                 "[ws091][widgets][bars][topbar]")
{
    auto engine = makeEngine();
    RackTopBar bar;
    bar.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    bar.setSize(1920, RackTopBar::preferredHeight(Density::Normal));
    bar.setState(engine->state());
    bar.setCpuPercent(23.0f);
    CHECK(bar.statusText().contains("kHz"));
    CHECK(bar.statusText().contains("CPU 23 %"));
    CHECK(bar.xruns() == 0);
    // WS-153 (c): el contador «0 cortes» se ve siempre con el audio abierto; la palabra «xrun» ya no sale en la barra.
    CHECK(bar.statusText().contains("0 cortes"));
    CHECK_FALSE(bar.statusText().contains("xrun"));
    const auto widthWithout = bar.statusArea().getWidth();

    engine->injectXruns(3);
    bar.setState(engine->state());
    CHECK(bar.xruns() == 3);
    CHECK(bar.statusText().contains("3 cortes"));
    CHECK_FALSE(bar.statusText().contains("xrun"));
    CHECK(bar.statusArea().getWidth() >= widthWithout); // el hueco del contador ya estaba reservado (88 px o más)
    CHECK(audit(bar.visibleParts(), bar.getLocalBounds()).empty());

    // Un solo corte va en singular.
    engine->injectXruns(1);
    bar.setState(engine->state());
    CHECK(bar.statusText().contains("1 corte"));
    CHECK_FALSE(bar.statusText().contains("1 cortes"));
}

TEST_CASE_METHOD(JuceFixture, "ws091 widget: the snapshot block shows the colour, the next one and opens Snapshots",
                 "[ws091][widgets][bars][topbar]")
{
    auto engine = makeEngine();
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 690);
    auto& block = view.topBar().snapshotBlock();
    const auto& state = engine->state();
    REQUIRE(state.activeSnapshotIndex >= 0);
    const auto active = static_cast<std::size_t>(state.activeSnapshotIndex);
    CHECK(block.content().colourArgb == state.snapshots[active].colourArgb);
    CHECK(block.content().name.startsWith(juce::String(state.activeSnapshotIndex + 1)));
    CHECK(block.getTitle().contains("Cues"));
    CHECK(block.isInteractive());
    CHECK_FALSE(view.snapshotsVisible());
    REQUIRE(static_cast<bool>(block.onClick));
    block.onClick(); // el toque en el bloque
    CHECK(view.snapshotsVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws091 widget: the mode bar never overlaps and labels turn into icons all at once",
                 "[ws091][widgets][bars][modebar]")
{
    auto engine = makeEngine();
    bool sawLabels = false, sawIcons = false;
    int audited = 0;
    for (const auto scale : kScales)
    {
        setCurrentTextScale(scale);
        for (const auto d : {Density::Normal, Density::Touch})
            for (const int width : kWidths)
            {
                RackModeBar bar;
                bar.setStyle(Theme(ThemeMode::Dark), d);
                bar.setSize(width, RackModeBar::preferredHeight(d));
                bar.setState(engine->state());
                INFO(densityName(d) << " texto " << static_cast<int>(scale) << " ancho " << width);
                CHECK(bar.plan().fits);
                CHECK(audit(bar.visibleParts(), bar.getLocalBounds()).empty());
                int withText = 0;
                for (const auto mode : kModes)
                {
                    auto& b = bar.modeButton(mode);
                    CHECK(b.getHeight() >= minTouchTarget(d));
                    CHECK(b.getWidth() >= minTouchTarget(d));
                    CHECK(b.getTitle().isNotEmpty()); // con o sin rótulo el botón conserva su nombre
                    withText += b.text().isNotEmpty() ? 1 : 0;
                }
                // Todos con rótulo o ninguno, nunca mezclados.
                CHECK((withText == 0 || withText == kModeCount));
                CHECK(bar.modesLabelled() == (withText == kModeCount));
                (bar.modesLabelled() ? sawLabels : sawIcons) = true;
                // Ajustes es sólo icono, con título.
                CHECK(bar.settingsButton().text().isEmpty());
                CHECK(bar.settingsButton().getTitle() == "Ajustes");
                CHECK(bar.settingsButton().getWidth() >= minTouchTarget(d));
                // La biblioteca (CA-b6) también es sólo icono, con título, y cabe como el resto
                CHECK(bar.libraryButton().text().isEmpty());
                CHECK(bar.libraryButton().getTitle() == "Biblioteca de plugins");
                CHECK(bar.libraryButton().getWidth() >= minTouchTarget(d));
                // La paleta es sólo icono, con título.
                CHECK(bar.paletteButton().text().isEmpty());
                CHECK(bar.paletteButton().getTitle() == "Paleta de comandos");
                CHECK(bar.paletteButton().getWidth() >= minTouchTarget(d));
                ++audited;
            }
    }
    CHECK(audited == 24);
    CHECK(sawLabels);
    CHECK(sawIcons);
}

TEST_CASE_METHOD(JuceFixture, "ws091 widget: the mode bar shows the Free counter and the latency, Pro has no counter",
                 "[ws091][widgets][bars][modebar]")
{
    auto free = makeEngine();
    RackModeBar bar;
    bar.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    bar.setSize(1920, RackModeBar::preferredHeight(Density::Normal));
    bar.setState(free->state());
    CHECK(bar.counterText().contains("canales"));
    CHECK(bar.counterText().contains("plugins"));
    CHECK_FALSE(bar.counterText().contains("Free")); // el rótulo «(Free)» de la v1 ya no va
    CHECK(bar.latencyText().startsWith("Latencia "));
    CHECK(bar.latencyText().endsWith(" ms"));
    CHECK_FALSE(bar.counterArea().isEmpty());

    auto pro = makeEngine(EditionLimits::unlimited());
    RackState state = pro->state();
    state.isFreeEdition = false;
    bar.setState(state);
    CHECK(bar.counterText().isEmpty());
    CHECK(bar.counterArea().isEmpty());
    CHECK_FALSE(bar.latencyArea().isEmpty());
}

TEST_CASE_METHOD(JuceFixture, "ws114 widget: the five modes are active and SHOW dims no mode",
                 "[ws114][widgets][bars][modebar]")
{
    RackModeBar bar;
    bar.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    bar.setSize(1366, RackModeBar::preferredHeight(Density::Normal));
    Mode chosen = Mode::Rack;
    int chosenCount = 0;
    juce::String reason;
    bar.onMode = [&](Mode m)
    {
        chosen = m;
        ++chosenCount;
    };
    bar.onModeBlocked = [&](const juce::String& r) { reason = r; };
    // WS-114 (c): Canales y Mapping tienen contenido; la franja no atenua ningun modo (ni con SHOW).
    for (const auto mode : {Mode::Rack, Mode::Chain, Mode::Cues, Mode::Channels, Mode::Mapping})
    {
        INFO(modeLabel(mode));
        auto& b = bar.modeButton(mode);
        CHECK(b.getAlpha() == 1.0f);
        CHECK_FALSE(bar.modeBlocked(mode));
        b.onClick();
        CHECK(chosen == mode);
    }
    CHECK(chosenCount == 5);
    CHECK(reason.isEmpty());
    // Un modo se puede atenuar con motivo (lo usaria un modo futuro) y entonces no cambia de vista.
    bar.setModeBlocked(Mode::Channels, true, juce::String::fromUTF8("Pr\xc3\xb3xima versi\xc3\xb3n"));
    CHECK(bar.modeButton(Mode::Channels).getAlpha() < 1.0f);
    bar.modeButton(Mode::Channels).onClick();
    CHECK(chosenCount == 5);
    CHECK(reason.startsWith(modeLabel(Mode::Channels)));
}

TEST_CASE_METHOD(JuceFixture, "ws091 widget: a status that confirms what was done shows no box and reserves no strip",
                 "[ws091][widgets][bars][notices]")
{
    // WS-253 (a): antes el estado salía como aviso flotante anclado al borde inferior; ahora una confirmación de lo que
    // se acaba de hacer no se muestra en ningún sitio y, por tanto, nada se mueve ni se tapa.
    auto engine = makeEngine();
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 690);
    const auto columnBefore = view.column(0)->getBounds();
    const auto barBefore = view.modeBar().getBounds();
    const auto topBarBefore = view.topBar().getBounds();
    CHECK_FALSE(view.reasonLine().active());

    // Un estado cualquiera: el de «Modo SHOW» al tocar el interruptor.
    view.topBar().showSwitch().onActivate();
    CHECK(alertsprobe::rackNotices(view).confirmed() >= 1); // la confirmación existe...
    CHECK(alertsprobe::rackNotices(view).count() == 0);     // ...pero no se muestra (CA-b1 la elimina del todo)
    CHECK_FALSE(view.reasonLine().active());
    CHECK(view.modeBar().reasonText().isEmpty());
    // Sin franja, sin caja: ni la columna ni las barras cambian de sitio.
    CHECK(view.column(0)->getBounds() == columnBefore);
    CHECK(view.modeBar().getBounds() == barBefore);
    CHECK(view.topBar().getBounds() == topBarBefore);
}

TEST_CASE_METHOD(JuceFixture, "ws091 widget: a rejected command shows its reason in the reason line as an error",
                 "[ws091][widgets][bars][notices]")
{
    auto engine = makeEngine();
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 690);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    // En SHOW el routing está bloqueado: mover un plugin se rechaza y el motivo sale en la línea de motivo (WS-253 a).
    CHECK(view.runAction("move:pl1:ch2:0") == "Bloqueado por el modo SHOW");
    REQUIRE(alertsprobe::rackNotices(view).count() >= 1);
    const auto last = alertsprobe::rackNotices(view).queue().items().back();
    CHECK(last.kind == FloatNoticeKind::Error);
    CHECK(last.text.find("modo SHOW") != std::string::npos);
    CHECK(view.reasonLine().active());
    CHECK(view.reasonLine().kind() == ReasonKind::Error);
    CHECK(view.modeBar().reasonText().containsIgnoreCase("show"));
}

TEST_CASE_METHOD(JuceFixture, "ws091 widget: the plugin screen bar is ctl + 2 barPad high and never overlaps",
                 "[ws091][widgets][bars][plugin]")
{
    auto engine = makeEngine(EditionLimits::unlimited());
    int audited = 0;
    for (const auto scale : kScales)
    {
        setCurrentTextScale(scale);
        for (const auto d : {Density::Normal, Density::Touch})
            for (const int width : {860, 1024, 1366})
            {
                PluginScreen screen(*engine);
                screen.setStyle(Theme(ThemeMode::Dark), d);
                screen.setSize(width, 800);
                screen.showPlugin(PluginId{3});
                const auto m = layoutFor(d, scale);
                INFO(densityName(d) << " texto " << static_cast<int>(scale) << " ancho " << width);
                CHECK(screen.headerBounds().getHeight() == m.ctl + 2 * m.barPad);
                CHECK(screen.headerBounds().getWidth() == width); // la barra ocupa todo el ancho
                std::vector<juce::Rectangle<int>> parts;
                for (auto* c : std::initializer_list<juce::Component*>{
                         &screen.backButton(), &screen.previousButton(), &screen.nextButton(), &screen.bypassToggle(),
                         &screen.paramsButton(), &screen.floatButton(), &screen.abButton(AbSlot::A),
                         &screen.abButton(AbSlot::B)})
                {
                    if (!c->isVisible())
                        continue;
                    CHECK(c->getHeight() == m.ctl);
                    CHECK(c->getWidth() >= m.ctl);
                    parts.push_back(c->getBounds());
                }
                CHECK(audit(parts, screen.headerBounds()).empty());
                // El cuerpo empieza debajo de la barra.
                CHECK(screen.bodyBounds().getY() >= screen.headerBounds().getBottom());
                ++audited;
            }
    }
    CHECK(audited == 18);
}

TEST_CASE_METHOD(JuceFixture, "ws091 widget: the plugin screen bar keeps its accessors and the bypass state",
                 "[ws091][widgets][bars][plugin]")
{
    auto engine = makeEngine(EditionLimits::unlimited());
    PluginScreen screen(*engine);
    screen.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    screen.setSize(1280, 800);
    engine->setListener([&screen](const RackChange&) { screen.refresh(); });
    screen.showPlugin(PluginId{3});
    CHECK(screen.backButton().getTitle() == "Volver al Rack");
    CHECK(screen.bypassToggle().getTitle() == "Bypass: inactivo"); // WS-139: dice el estado
    CHECK_FALSE(screen.bypassToggle().isActive());
    screen.bypassToggle().onClick(); // el toque en «B» llega al motor
    CHECK(screen.bypassToggle().isActive());
    CHECK(screen.bypassToggle().isSelected());
    screen.bypassToggle().onClick();
    CHECK_FALSE(screen.bypassToggle().isActive());
    // Con la ventana ancha, Volver lleva rótulo; con la estrecha pasa a sólo icono.
    screen.setSize(1366, 800); // WS-139: con 1280 la fila unica ya prefiere icono para dejar sitio a canales y pestanas
    CHECK(screen.backButton().text() == "Volver");
    screen.setSize(520, 800);
    CHECK(screen.backButton().text().isEmpty());
    CHECK(screen.backButton().getTitle() == "Volver al Rack");
}

TEST_CASE_METHOD(JuceFixture, "ws091 widget: 1366x768 fits three full modules and 1920x1080 fits six with the footer",
                 "[ws091][widgets][bars][cards]")
{
    // Alto de cliente de 1366x768 y de 1920x1080 al 100 % (anexo C del ADR-0010): 690 y 1002.
    const struct
    {
        int w, h, full;
    } screens[] = {{1366, 690, 3},
                   {1920, 1002, 6}}; // WS-180 (b): módulo de 64 px; WS-205: el pie con la ruta resta uno
    for (const auto& s : screens)
    {
        auto engine = makeEngine();
        RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
        view.setSize(s.w, s.h);
        const auto m = layoutFor(Density::Normal, TextScale::Normal);
        INFO(s.w << "x" << s.h);
        REQUIRE(view.columnCount() > 0);
        int withFooter = 0;
        for (int i = 0; i < view.columnCount(); ++i)
        {
            const auto zone = view.column(i)->cards().zoneSize();
            // Un canal inactivo (fuera del límite de la edición) no lleva pie y conserva la zona entera: un módulo más.
            const bool active = view.column(i)->view().active;
            CHECK(cardCapacity(m, zone.y, CardForm::Full) == (active ? s.full : s.full + 1));
            withFooter += active ? 1 : 0;
        }
        REQUIRE(withFooter > 0);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws091 widget: Touch at 1366 keeps one row with four channels",
                 "[ws091][widgets][bars][cards]")
{
    // Cuatro canales (el fixture sin el quinto canal inactivo del escenario Demo): una sola fila en Tactil a 1366.
    auto engine = makeEngine(kReferenceLimits, MockScenario::FixtureOnly);
    RackView view(*engine, {Density::Touch, ThemeMode::Dark, false});
    view.setSize(1366, 690);
    REQUIRE(view.columnCount() == 4);
    CHECK(view.grid().rows == 1);
    const auto y = view.column(0)->getY();
    for (int i = 1; i < 4; ++i)
        CHECK(view.column(i)->getY() == y);
    // Con el alto de la v2 cabe al menos una tarjeta llena por tira.
    const auto m = layoutFor(Density::Touch, TextScale::Normal);
    CHECK(cardCapacity(m, view.column(0)->cards().zoneSize().y, CardForm::Full) >= 1);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws091 widget: the bars keep working in the light theme and with the density changed live",
                 "[ws091][widgets][bars]")
{
    auto engine = makeEngine();
    RackView view(*engine, {Density::Normal, ThemeMode::Dark, false});
    view.setSize(1366, 800);
    CHECK(view.topBar().getHeight() == RackTopBar::preferredHeight(Density::Normal));
    view.setThemeMode(ThemeMode::Light);
    CHECK(view.topBar().themeMode() == ThemeMode::Light);
    CHECK(view.modeBar().themeMode() == ThemeMode::Light);
    view.setDensity(Density::Touch);
    CHECK(view.topBar().getHeight() == RackTopBar::preferredHeight(Density::Touch));
    CHECK(view.modeBar().getHeight() == RackModeBar::preferredHeight(Density::Touch));
    CHECK(view.modeBar().getY() == view.topBar().getBottom()); // WS-114 (b): la franja va bajo la barra superior
    CHECK(audit(view.topBar().visibleParts(), view.topBar().getLocalBounds()).empty());
    CHECK(audit(view.modeBar().visibleParts(), view.modeBar().getLocalBounds()).empty());
}
