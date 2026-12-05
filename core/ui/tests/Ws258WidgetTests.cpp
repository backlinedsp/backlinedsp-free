// WS-258: widgets JUCE sin ventana de los flecos visibles de los avisos tras la beta.27: D1 (campana en el indicador
// con el audio cerrado), D2 (⊗ delante de la hora de un fallo vigente), D3 (la insignia corta de SHOW es sólo el
// candado), D5 (el cue de 4 cifras cabe en el mínimo) y D6 (los mínimos de ventana no cambian). Sin escritorio real,
// sin dispositivos y sin entrada simulada. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/CutsCounter.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/NoticePanel.h"
#include "backlinedsp/ui/RackBars.h"
#include "backlinedsp/ui/rack/EngineAlertsLogic.h"
#include "backlinedsp/ui/rack/IndicatorLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/WindowLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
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
    JuceFixture()
    {
        FontRegistry::instance().ensureLoaded();
    }
};

constexpr Density kDensities[] = {Density::Compact, Density::Normal, Density::Touch};
constexpr TextScale kScales[] = {TextScale::Normal, TextScale::Large, TextScale::XLarge};

std::unique_ptr<MockEngine> makeEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error));
    engine->setListenPublished(true);
    return engine;
}

/// El lado del icono del indicador y de la insignia (misma regla que `iconSideFor` de `CutsCounter.cpp`).
int iconSide(Density d, TextScale s)
{
    return std::clamp(layoutFor(d, s).ctl / 2, 16, 24);
}

/// Pinta el indicador entero en una imagen (para que `idleIcon()` diga qué dibujó).
void paintOnce(CutsCounter& counter)
{
    juce::Image img(juce::Image::ARGB, std::max(1, counter.getWidth()), std::max(1, counter.getHeight()), true);
    juce::Graphics g(img);
    counter.paintEntireComponent(g, false);
}

NoticePanelRow row(const std::string& key, const std::string& text, bool alert)
{
    NoticePanelRow r;
    r.key = key;
    r.label = "21:04";
    r.text = text;
    r.muted = true;
    r.alert = alert;
    return r;
}

void openList(NoticePanel& panel, Density d, TextScale scale, std::vector<NoticePanelRow> rows)
{
    panel.setStyle(ThemeMode::Dark, d, scale);
    panel.setSize(1366, 768);
    panel.setAnchor(120, 1300);
    panel.open(NoticePanel::Kind::List, "Avisos", std::move(rows));
}

/// Una barra superior de prueba con el estado del motor (como `ws253r6b cue`).
struct BarCase
{
    int solos = 1;
    bool show = true;
    int cues = 0; ///< 0 = los del fixture
    AlertsLook look = AlertsLook::Amber;
};
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws258 d1 indicator: nothing to count draws the bell at every level, anything else does not",
                 "[ws258][indicator][widget]")
{
    for (const auto density : kDensities)
        for (const auto scale : kScales)
            for (const auto level : {IndicatorLevel::Full, IndicatorLevel::Short, IndicatorLevel::Badge})
            {
                INFO(static_cast<int>(density) << " " << static_cast<int>(scale) << " " << static_cast<int>(level));
                const auto make = [&](bool cutsVisible, std::uint64_t cuts, AlertsState alerts)
                {
                    auto counter = std::make_unique<CutsCounter>();
                    counter->setStyle(ThemeMode::Dark, density, scale);
                    counter->setCutsVisible(cutsVisible);
                    CutsSummary summary;
                    summary.known = cutsVisible;
                    summary.total = cuts;
                    counter->setSummary(summary, 0);
                    counter->setAlerts(alerts);
                    counter->setLevel(level);
                    counter->setBounds(0, 0, counter->widthFor(level), layoutFor(density, scale).ctl);
                    paintOnce(*counter);
                    return counter;
                };
                // Audio cerrado y sin avisos: la campana (gris), nunca la «i».
                CHECK(make(false, 0, AlertsState{})->idleIcon() == CutsCounter::IdleIcon::Bell);
                // Con avisos, con cortes o con un fallo en rojo no es el reposo.
                CHECK(make(false, 0, AlertsState{AlertsLook::Amber, 3})->idleIcon() == CutsCounter::IdleIcon::None);
                CHECK(make(true, 7, AlertsState{})->idleIcon() == CutsCounter::IdleIcon::None);
                CHECK(make(true, 0, AlertsState{})->idleIcon() == CutsCounter::IdleIcon::None);
                CHECK(make(false, 0, AlertsState{AlertsLook::Red, 1})->idleIcon() == CutsCounter::IdleIcon::None);
            }
}

TEST_CASE_METHOD(JuceFixture, "ws258 d1 indicator: the bell keeps the width, the text and the accessible name",
                 "[ws258][indicator][widget]")
{
    // El texto «Avisos» y el nombre accesible no cambian (el icono no entra en ninguno de los dos).
    CHECK(indicator::labelFor(false, 0, AlertsState{}, IndicatorLevel::Full).alerts == "Avisos");
    CHECK(indicator::accessibleName(false, CutsSummary{}, AlertsState{}, false) ==
          "Avisos: ninguno. Abrir el panel de avisos y cortes");
    for (const auto density : kDensities)
        for (const auto scale : kScales)
        {
            CutsCounter closed;
            closed.setStyle(ThemeMode::Dark, density, scale);
            closed.setCutsVisible(false);
            closed.setAlerts(AlertsState{});
            for (const auto level : {IndicatorLevel::Full, IndicatorLevel::Short, IndicatorLevel::Badge})
            {
                closed.setLevel(level);
                const int w = closed.widthFor(level);
                closed.setBounds(0, 0, w, layoutFor(density, scale).ctl);
                INFO(static_cast<int>(density) << " " << static_cast<int>(scale) << " " << static_cast<int>(level));
                CHECK(closed.contentFits());
                // La campana mide como cualquier icono del indicador: un lado y nada más en el nivel de insignia.
                if (level == IndicatorLevel::Badge)
                    CHECK(w >= iconSide(density, scale));
            }
        }
}

TEST_CASE_METHOD(JuceFixture, "ws258 d2 list: only standing failures draw the icon and the hours stay aligned",
                 "[ws258][notices][widget]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const std::string text = "No se pudo guardar la sesion: el disco esta lleno.";
        NoticePanel none;
        openList(none, density, TextScale::Normal, {row("a", text, false), row("b", text, false)});
        NoticePanel mixed;
        openList(mixed, density, TextScale::Normal,
                 {row("a", text, true), row("b", text, false), row("c", text, false)});
        INFO(static_cast<int>(density));

        // Sin ningun fallo vigente la lista es la de siempre: ningun icono ni hueco.
        CHECK(none.rowIconBounds(0).isEmpty());
        CHECK(none.rowIconBounds(1).isEmpty());

        // Con uno: el icono sale en su fila y en ninguna otra.
        REQUIRE_FALSE(mixed.rowIconBounds(0).isEmpty());
        CHECK(mixed.rowIconBounds(1).isEmpty());
        CHECK(mixed.rowIconBounds(2).isEmpty());
        const auto icon = mixed.rowIconBounds(0);
        CHECK(icon.getWidth() == icon.getHeight());
        CHECK(mixed.rowBounds(0).contains(icon));

        // Las horas y los textos de las tres filas quedan alineados; el texto se corre justo el icono y su hueco.
        const int x0 = mixed.rowTextBounds(0).getX();
        CHECK(mixed.rowTextBounds(1).getX() == x0);
        CHECK(mixed.rowTextBounds(2).getX() == x0);
        CHECK(x0 - none.rowTextBounds(0).getX() == icon.getWidth() + 4);
        CHECK(icon.getRight() < x0);

        // El texto sigue entero.
        std::string joined;
        for (const auto& l : mixed.rowLines(0))
            joined += (joined.empty() ? "" : " ") + l;
        CHECK(joined == text);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws258 d2 list: the icon fits every density and letter and rows keep their height",
                 "[ws258][notices][widget]")
{
    for (const auto density : kDensities)
        for (const auto scale : kScales)
        {
            const std::string text(120, 'x');
            NoticePanel panel;
            openList(panel, density, scale, {row("a", "texto corto", true), row("b", text + " " + text, false)});
            INFO(static_cast<int>(density) << " " << static_cast<int>(scale));
            const auto icon = panel.rowIconBounds(0);
            REQUIRE_FALSE(icon.isEmpty());
            CHECK(panel.rowBounds(0).contains(icon));
            CHECK(panel.rowBounds(0).getHeight() >= layoutFor(density, scale).ctl);
            CHECK(panel.rowBounds(1).getHeight() >= layoutFor(density, scale).ctl);
            CHECK(panel.rowTextBounds(0).getWidth() >= 80);
            CHECK(panel.rowTextBounds(1).getWidth() >= 80);
        }
}

namespace
{
std::unique_ptr<RackTopBar> makeBar(MockEngine& engine, const BarCase& c, Density density, TextScale scale, int width)
{
    auto st = engine.state();
    if (c.cues > 0)
    {
        REQUIRE_FALSE(st.snapshots.empty());
        const auto first = st.snapshots[0];
        st.snapshots.assign(static_cast<std::size_t>(c.cues), first);
        st.activeSnapshotIndex = c.cues - 1;
    }
    const auto m = layoutFor(density, scale);
    auto bar = std::make_unique<RackTopBar>();
    bar->setStyle(ThemeMode::Dark, density, scale);
    bar->setSize(width, m.ctl + 2 * m.barPad);
    bar->setAlerts(AlertsState{c.look, c.look == AlertsLook::Off ? 0 : 3});
    bar->setState(st);
    return bar;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws258 d3 bar: the short SHOW badge is only the lock and the longer ones keep their text",
                 "[ws258][bars][widget]")
{
    int shortSeen = 0, longSeen = 0;
    for (const auto density : kDensities)
        for (const auto scale : kScales)
            for (const int width : {minimumWindowSizeFor(density, scale).width, 1366, 1920})
            {
                auto engine = makeEngine();
                (void)engine->setSolo(engine->state().channels[0].id, true);
                engine->injectXruns(7);
                REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
                const auto bar = makeBar(*engine, BarCase{}, density, scale, width);
                const auto& title = bar->titleGeometry();
                INFO(static_cast<int>(density) << " " << static_cast<int>(scale) << " ancho " << width);
                REQUIRE_FALSE(title.badge.isEmpty());
                if (title.badgeText == BadgeText::Short)
                {
                    CHECK(title.badge.getWidth() == iconSide(density, scale));
                    ++shortSeen;
                }
                else
                {
                    CHECK(title.badge.getWidth() > iconSide(density, scale) + 20); // lleva texto
                    ++longSeen;
                }
            }
    CHECK(shortSeen > 0); // la ventana mínima con letra grande es uno de esos casos
    CHECK(longSeen > 0);
}

TEST_CASE_METHOD(JuceFixture, "ws258 d3 bar: the SHOW button and its accessible name are untouched",
                 "[ws258][bars][widget]")
{
    for (const bool show : {false, true})
    {
        auto engine = makeEngine();
        (void)engine->setShowMode(show);
        REQUIRE(engine->state().showMode == show);
        const auto bar =
            makeBar(*engine, BarCase{0, show, 0, AlertsLook::Off}, Density::Normal, TextScale::Large, 1038);
        CHECK(bar->showSwitch().isVisible());
        CHECK(bar->showSwitch().getTitle() ==
              juce::String::fromUTF8(show ? "Modo SHOW activado" : "Modo SHOW desactivado"));
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws258 d5 cue: 4 digit cue numbers fit at the real minimum window of every density and letter",
                 "[ws258][bars][widget]")
{
    int fitted = 0;
    int numberOnly = 0;
    for (const int solos : {0, 1, 3})
    {
        auto engine = makeEngine();
        for (int i = 0; i < solos; ++i)
            REQUIRE(engine->setSolo(engine->state().channels[static_cast<std::size_t>(i)].id, true) ==
                    CommandResult::Ok);
        engine->injectXruns(7);
        for (const bool show : {false, true})
        {
            (void)engine->setShowMode(show);
            REQUIRE(engine->state().showMode == show);
            for (const auto density : kDensities)
                for (const auto scale : kScales)
                    for (const auto look : {AlertsLook::Off, AlertsLook::Amber, AlertsLook::Red})
                        for (const int variant : {0, 1, 2, 3})
                            for (const int cues : {1000, 8888})
                            {
                                // El peor texto REAL del indicador de solo (como `ws253r6b cue`): 0 = el del fixture;
                                // 1 = un canal con un nombre de 14 «W»; 2 = «12 canales»; 3 = 120 canales («99+»).
                                if (solos == 0 && variant != 0)
                                    continue;
                                if (variant == 2 && solos < 3)
                                    continue;
                                auto st = engine->state();
                                if (variant == 1 && solos == 1)
                                    st.channels.at(0).name = std::string(listen::kChipChannelChars, 'W');
                                if (variant >= 2 && st.listen.known)
                                    st.listen.soloActive.assign(variant == 2 ? 12u : 120u, st.listen.soloActive.at(0));
                                REQUIRE_FALSE(st.snapshots.empty());
                                const auto first = st.snapshots[0];
                                st.snapshots.assign(static_cast<std::size_t>(cues), first);
                                st.activeSnapshotIndex = cues - 1;
                                const auto minimum = minimumWindowSizeFor(density, scale);
                                const auto m = layoutFor(density, scale);
                                RackTopBar bar;
                                bar.setStyle(ThemeMode::Dark, density, scale);
                                bar.setSize(minimum.width, m.ctl + 2 * m.barPad);
                                bar.setAlerts(AlertsState{look, look == AlertsLook::Off ? 0 : 3});
                                bar.setState(st);
                                INFO(static_cast<int>(density)
                                     << " " << static_cast<int>(scale) << " " << solos << " solo(s)"
                                     << (show ? " SHOW" : "") << " avisos " << static_cast<int>(look) << " variante "
                                     << variant << " cue " << cues << " ventana " << minimum.width);
                                const auto parts = bar.visibleParts();
                                CHECK(bar.plan().fits);
                                for (std::size_t a = 0; a < parts.size(); ++a)
                                {
                                    CHECK(bar.getLocalBounds().contains(parts[a]));
                                    for (std::size_t b = a + 1; b < parts.size(); ++b)
                                        CHECK_FALSE(parts[a].intersects(parts[b]));
                                }
                                CHECK(bar.indicator().contentFits());
                                if (bar.soloIndicator().isVisible())
                                    CHECK(bar.soloIndicator().contentFits());
                                // H1 (QA): el número del cue cabe en SU casilla (la del bloque de snapshot en «sólo
                                // número»: muestra de 6 px y hueco de 8 px, como `SnapshotBlock::paint`), no sólo sin
                                // solapar a los vecinos.
                                if (static_cast<int>(bar.plan().level) >= static_cast<int>(TopBarLevel::NumberOnly))
                                {
                                    const auto number = bar.snapshotBlock().content().number;
                                    CHECK(number.getIntValue() == cues);
                                    const int numberW = juce::GlyphArrangement::getStringWidthInt(
                                        FontRegistry::instance().consoleFont(ConsoleRole::CueTitle, density, scale),
                                        number);
                                    CHECK(numberW <= bar.snapshotBlock().getWidth() - (6 + 8));
                                    ++numberOnly;
                                }
                                ++fitted;
                            }
        }
    }
    CHECK(fitted > 3 * 2 * 3 * 3 * 3 * 2);
    CHECK(numberOnly > 0); // los mínimos más apretados dejan el cue en «sólo número»
}

TEST_CASE_METHOD(JuceFixture, "ws258 d6 window: the minimum windows keep their beta.27 values", "[ws258][bars][widget]")
{
    // Suelo explícito (WS-258 D6): los mínimos de WS-253 (ronda 6). La medida de la barra puede bajar (D3); la ventana
    // no. Si la barra crece por encima del suelo, la ventana sube y esta tabla se actualiza a conciencia.
    struct Expect
    {
        Density density;
        TextScale scale;
        int width;
    };
    const Expect table[] = {{Density::Compact, TextScale::Normal, 1024}, {Density::Compact, TextScale::Large, 1024},
                            {Density::Compact, TextScale::XLarge, 1024}, {Density::Normal, TextScale::Normal, 1024},
                            {Density::Normal, TextScale::Large, 1038},   {Density::Normal, TextScale::XLarge, 1129},
                            {Density::Touch, TextScale::Normal, 1180},   {Density::Touch, TextScale::Large, 1188},
                            {Density::Touch, TextScale::XLarge, 1308}};
    for (const auto& e : table)
    {
        INFO(static_cast<int>(e.density) << " " << static_cast<int>(e.scale));
        CHECK(minimumWindowSizeFor(e.density, e.scale).width == e.width);
        CHECK(RackTopBar::requiredWindowWidth(e.density, e.scale) <= e.width);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws258 center: a notice that arrives after the previous refresh in the same millisecond is kept",
                 "[ws258][notices][widget]")
{
    // La carrera de 1 ms de `clearSession`: con el reloj de pared parado (todo ocurre en el mismo milisegundo) un aviso
    // del motor que llega DESPUÉS del refresco anterior y ANTES del estado de la sesión nueva se conserva, y uno que
    // llegó antes de ese refresco se va. El reloj lógico de `AppShell::centerPut` lo garantiza sin empates.
    auto engine = makeEngine();
    AppShellOptions options;
    options.animate = false;
    options.autoRefresh = false;
    AppShell shell(*engine, options);
    shell.setSize(1366, 768);
    shell.setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
    shell.centerClockMs = [] { return std::int64_t{5000}; }; // el reloj no avanza
    juce::uint32 now = 1000;
    const auto refresh = [&]
    {
        now += 100;
        shell.refresh(now);
    };
    const auto put = [&](const std::string& text)
    {
        CommandOutcome o;
        o.type = "notice";
        o.result = CommandResult::NoChange;
        o.errorCode = "plugin.exception";
        o.message = text;
        o.level = "warning";
        shell.showOutcome(o);
    };
    const std::string before = "Plugin A dio un error interno al mostrar un valor. El recall se aplicÃ³ entero.";
    const std::string after = "Plugin B dio un error interno al mostrar un valor. El recall se aplicÃ³ entero.";
    refresh();
    put(before);
    refresh();  // el refresco anterior: lo de antes queda atras
    put(after); // llega despues del refresco y antes del estado de la sesion nueva
    REQUIRE(shell.noticeCenter().contains(engineAlertKey("plugin.exception", before)));
    REQUIRE(shell.noticeCenter().contains(engineAlertKey("plugin.exception", after)));
    (void)engine->newSession();
    refresh();
    CHECK_FALSE(shell.noticeCenter().contains(engineAlertKey("plugin.exception", before)));
    CHECK(shell.noticeCenter().contains(engineAlertKey("plugin.exception", after)));
}

TEST_CASE_METHOD(JuceFixture,
                 "ws258 center: a wall clock that goes back never makes a stamp go back and the list stays in order",
                 "[ws258][notices][widget]")
{
    // H2 (QA): si el reloj de pared retrocede (cambio de hora), los avisos nuevos siguen llevando una marca mayor que
    // la del refresco anterior: su hora mostrada se queda en el último sello +1 ms hasta que el reloj lo alcance, y la
    // lista sigue ordenada por llegada (lo más reciente primero).
    auto engine = makeEngine();
    AppShellOptions options;
    options.animate = false;
    options.autoRefresh = false;
    AppShell shell(*engine, options);
    shell.setSize(1366, 768);
    shell.setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
    std::int64_t clock = 5000;
    shell.centerClockMs = [&clock] { return clock; };
    juce::uint32 now = 1000;
    const auto refresh = [&]
    {
        now += 100;
        shell.refresh(now);
    };
    const auto put = [&](const std::string& who)
    {
        CommandOutcome o;
        o.type = "notice";
        o.result = CommandResult::NoChange;
        o.errorCode = "plugin.exception";
        o.message = who + " dio un error interno al mostrar un valor. El recall se aplic\xC3\xB3 entero.";
        o.level = "warning";
        shell.showOutcome(o);
        return engineAlertKey("plugin.exception", o.message);
    };
    const auto stampOf = [&](const std::string& key)
    {
        const auto* n = shell.noticeCenter().find(key);
        REQUIRE(n != nullptr);
        return n->atMs;
    };
    refresh();
    const auto a = put("Plugin A");
    refresh();
    clock = 100; // el reloj de pared retrocede
    const auto b = put("Plugin B");
    refresh();
    const auto c = put("Plugin C");
    CHECK(stampOf(b) > stampOf(a));
    CHECK(stampOf(c) > stampOf(b));
    CHECK(stampOf(b) == stampOf(a) + 1); // la hora mostrada queda en el último sello + 1 ms
    clock = 9000;                        // el reloj lo alcanza: vuelve a mandar
    refresh();
    const auto d = put("Plugin D");
    CHECK(stampOf(d) ==
          9001); // el reloj (9000) ya alcanzó lo sellado; el aviso va un milisegundo por delante del refresco
    // La lista, de lo más reciente a lo más antiguo, es el orden de llegada.
    std::vector<std::string> order;
    for (const auto* n : shell.noticeCenter().listOrder())
        if (n->key == a || n->key == b || n->key == c || n->key == d)
            order.push_back(n->key);
    REQUIRE(order.size() == 4);
    CHECK(order[0] == d);
    CHECK(order[1] == c);
    CHECK(order[2] == b);
    CHECK(order[3] == a);
}
