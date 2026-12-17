// WS-261 (parte c de WS-190): lo que ve el usuario de la edición Free, sin ventanas de escritorio, sobre la fuente
// simulada con procesos inventados. Sin extensiones (la Free no registra ninguna): el panel de avisos y cortes sólo
// tiene «Avisos» e «Historial de cortes»; el detalle de un corte no remite a los procesos; la paleta no ofrece
// «Procesos del equipo»; la ayuda no tiene textos `procesos.*`; el hueco de Ajustes › Datos y sesión › Versiones sale
// sólo si la app pasó una línea (la frase de la Free vive en free/app y se prueba en free/tests). Normal y Táctil.
// Nombres de TEST_CASE sólo ASCII; los nombres de proceso son inventados.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/CortesPanel.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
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

constexpr std::int64_t kNow = 1'800'000'000'000;
constexpr Density kDensities[] = {Density::Normal, Density::Touch};

CutEntry cutEntry(std::uint64_t seq, std::int64_t agoMs, std::vector<CutProcess> top)
{
    CutEntry e;
    e.seq = seq;
    e.type = CutEntryType::Cut;
    e.kind = CutKind::Late;
    e.source = "callback";
    e.valueMs = 23.0;
    e.periodMs = 5.333;
    e.msSinceStreamStart = 220'000.0;
    e.atMs = kNow - agoMs;
    e.wallTimeMs = kNow - agoMs;
    e.wallTime = "2026-11-12T21:07:42.000+01:00";
    e.topProcesses = std::move(top);
    return e;
}

CutsSummary twoCuts()
{
    CutsSummary s;
    s.known = true;
    s.late = 2;
    s.total = 2;
    CutsSince since;
    since.wallTimeMs = kNow - 600'000;
    since.wallTime = "2026-11-12T21:04:00.000+01:00";
    since.reason = SinceReason::Open;
    s.since = since;
    s.last = cutEntry(2, 12'000, {});
    s.lastSeq = 2;
    return s;
}

struct FreeShell
{
    explicit FreeShell(Density d)
    {
        std::string error;
        REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                     error));
        AppShellOptions o; // como la Free: sin extensiones
        o.density = d;
        o.animate = false;
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(1366, 1500);
        shell->setTextFocusProbe([] { return false; });
        shell->setVisible(true);
        shell->refresh(now);
        shell->rack().topBar().setClock([] { return kNow; });
        shell->rack().cutsPanel().setClock([] { return kNow; });
        engine->setCutsNow(kNow, "2026-11-12T21:30:00.000+01:00");
        engine->injectProcessList({{"programa-a.exe", 100, 28.4, 812.0, false}}, 41.0, "2026-11-12T21:07:44.000+01:00");
        // Cortes con procesos activos en el momento: en la Free no se explican.
        engine->injectCutsLog({cutEntry(1, 60'000, {{"programa-a.exe", 28.0}, {"programa-b.exe", 19.0}}),
                               cutEntry(2, 12'000, {{"programa-a.exe", 33.0}})});
        engine->injectCuts(twoCuts());
        now += 100;
        shell->refresh(now);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};

bool contains(const juce::String& text, const char* needle)
{
    return text.contains(juce::String::fromUTF8(needle));
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws261 free panel: only Avisos and Historial de cortes, no Procesos tab, never asks the engine",
                 "[ws261][widget][panel]")
{
    for (const auto d : kDensities)
    {
        FreeShell rig(d);
        rig.shell->rack().topBar().cutsCounter().onClick();
        auto& panel = rig.shell->rack().cutsPanel();
        REQUIRE(panel.isOpen());
        CHECK(panel.hasTabBar());
        CHECK(panel.tabIds() == std::vector<std::string>{"avisos", "cortes"});
        CHECK(panel.tabButtonFor("test.processes") == nullptr);
        CHECK(panel.tabButtonFor("core.processes") == nullptr);
        const auto ctl = layoutFor(d, TextScale::Normal).ctl;
        for (const auto id : {"avisos", "cortes"})
        {
            auto* b = panel.tabButtonFor(id);
            REQUIRE(b != nullptr);
            CHECK(b->isVisible());
            CHECK(b->getHeight() >= ctl);
            CHECK(b->getWidth() >= ctl);
        }
        // Una pestaña que no existe se ignora (lo que hacía la entrada de paleta de antes).
        panel.setTab("test.processes");
        CHECK(panel.tabId().empty());
        // Con el panel abierto y pasando los segundos, la Free no consulta la lista de procesos: sin peticiones el
        // muestreador del motor no arranca.
        for (int i = 0; i < 10; ++i)
            panel.tickOnce();
        CHECK(rig.engine->processRequests() == 0);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws261 free history: the detail of a cut does not mention the processes",
                 "[ws261][widget][history]")
{
    for (const auto d : kDensities)
    {
        FreeShell rig(d);
        rig.shell->rack().topBar().cutsCounter().onClick();
        auto& panel = rig.shell->rack().cutsPanel();
        panel.setFilter(cuts::HistoryFilter::All);
        panel.selectHistoryRow(1);
        panel.tickOnce();
        REQUIRE_FALSE(panel.historyRows().empty());
        for (const auto& row : panel.historyRows())
        {
            INFO(row.seq);
            CHECK(row.extension.empty());
            CHECK(row.detail.find("Entonces trabajaban") == std::string::npos);
        }
        const auto text = panel.bodyText();
        CHECK_FALSE(contains(text, "Entonces trabajaban"));
        CHECK_FALSE(contains(text, "Abre «Procesos»"));
        CHECK_FALSE(contains(text, "coincidió con"));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws261 free palette and help: no Procesos entry and no procesos help texts",
                 "[ws261][widget][palette]")
{
    for (const auto d : kDensities)
    {
        FreeShell rig(d);
        rig.shell->openPalette();
        REQUIRE(rig.shell->paletteVisible());
        const auto& all = rig.shell->palette().results();
        CHECK(std::none_of(all.begin(), all.end(),
                           [](const PaletteCommand& c) { return c.action == PaletteAction::Extension; }));
        CHECK(std::none_of(all.begin(), all.end(),
                           [](const PaletteCommand& c) { return c.title.find("Procesos") != std::string::npos; }));
        rig.shell->palette().setQuery("proc");
        for (const auto& c : rig.shell->palette().results())
            CHECK(c.title.find("Procesos") == std::string::npos);
    }
    for (const char* id : {"procesos.pestana", "procesos.lista", "procesos.orden", "procesos.coincide",
                           "procesos.backlinedsp", "procesos.comocerrar", "procesos.copiarnombre"})
    {
        INFO(id);
        CHECK(help::find(id) == nullptr);
    }
    // Las pestañas de core siguen con su ayuda.
    CHECK(help::find("cortes.pestana") != nullptr);
    CHECK(help::find("cortes.avisos") != nullptr);
}

TEST_CASE_METHOD(JuceFixture, "ws261 settings: the edition line shows under Versiones only when the app passes one",
                 "[ws261][widget][settings]")
{
    const std::string note = "Línea de la edición de ejemplo.";
    for (const auto d : kDensities)
    {
        for (const bool withNote : {false, true})
        {
            FreeShell rig(d);
            SettingsInfo info;
            info.dataDir = "C:/datos/ejemplo";
            info.appVersion = "1.0.0-beta.28";
            info.engineVersion = "1.0.0-beta.28";
            if (withNote)
                info.editionNote = note;
            rig.shell->setSettingsInfo(info);
            rig.shell->openSettings(SettingsSection::Data);
            rig.now += 100;
            rig.shell->refresh(rig.now);
            const auto texts = rig.shell->settings().contentTexts();
            const auto found = std::any_of(texts.begin(), texts.end(), [&](const juce::String& t)
                                           { return t == juce::String::fromUTF8(note.c_str()); });
            CHECK(found == withNote);
            // Siempre sigue la línea de versiones, y la de la edición va justo después.
            const auto versions = std::find_if(texts.begin(), texts.end(), [](const juce::String& t)
                                               { return t.startsWith(juce::String::fromUTF8("Aplicación ")); });
            REQUIRE(versions != texts.end());
            if (withNote)
                CHECK(*(versions + 1) == juce::String::fromUTF8(note.c_str()));
        }
    }
}
