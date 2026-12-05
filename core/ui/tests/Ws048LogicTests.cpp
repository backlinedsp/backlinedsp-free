// WS-048 (b): lógica pura de la latencia por plugin: textos en ms, filtro por tope, orden, aviso al insertar, barra de
// presupuesto y el campo del presupuesto en MockEngine (con el modo SHOW). Sin JUCE. Nombres sólo ASCII
// (ctest/Windows).

#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
PluginDescription plugin(const char* name, int samples48k, bool varies = false)
{
    PluginDescription d;
    d.ref.format = PluginFormatId::Clap;
    d.ref.uid = std::string("ws048.") + name;
    d.ref.name = name;
    d.ref.vendor = "Prueba";
    d.latencySamples48k = samples48k;
    d.latencyVariesWithBuffer = varies;
    return d;
}

std::vector<std::string> namesOf(const std::vector<PluginDescription>& catalog, const std::vector<std::size_t>& rows)
{
    std::vector<std::string> names;
    for (const auto r : rows)
        names.push_back(catalog[r].ref.name);
    return names;
}

std::unique_ptr<MockEngine> loadEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::FixtureOnly,
                                         EditionLimits::unlimited(), engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}
} // namespace

TEST_CASE("ws048 text: formatMs uses a decimal comma, one digit and drops .0", "[ws048][ui][latency]")
{
    CHECK(formatMs(0.0) == "0,0 ms");
    CHECK(formatMs(5.0) == "5,0 ms");
    CHECK(formatMs(6.3) == "6,3 ms");
    CHECK(formatMs(2.0 / 3.0) == "0,7 ms");
    CHECK(formatMs(4.96) == "5,0 ms"); // redondea a la décima y conserva el decimal
    CHECK(formatMs(120.4) == "120,4 ms");
    CHECK(formatMs(-1.0) == "?");
}

TEST_CASE("ws048 text: the label scales to the current rate and shows ? when unmeasured", "[ws048][ui][latency]")
{
    const auto measured = plugin("a", 32);
    REQUIRE(pluginLatencyMs(measured).has_value());
    CHECK(*pluginLatencyMs(measured) == Catch::Approx(32.0 / 48.0));
    CHECK(latencyLabel(measured) == "0,7 ms");
    CHECK(*pluginLatencySamplesAt(measured, 48000.0) == 32);
    CHECK(*pluginLatencySamplesAt(measured, 96000.0) == 64);
    CHECK(*pluginLatencySamplesAt(measured, 44100.0) == 29); // 32 * 44100 / 48000 = 29,4
    // En ms no depende de la tasa: la proporción se cancela.
    CHECK(latencyLabel(plugin("b", 480)) == "10,0 ms");

    const auto unknown = plugin("c", -1);
    CHECK_FALSE(pluginLatencyMs(unknown).has_value());
    CHECK_FALSE(pluginLatencySamplesAt(unknown, 48000.0).has_value());
    CHECK(latencyLabel(unknown) == "?");
}

TEST_CASE("ws048 text: the detail line gives samples at the current rate and says when it varies",
          "[ws048][ui][latency]")
{
    CHECK(latencyDetailText(plugin("a", 96), 48000.0) == "2,0 ms (96 muestras a 48 kHz)");
    CHECK(latencyDetailText(plugin("a", 96), 44100.0) == "2,0 ms (88 muestras a 44,1 kHz)");
    const auto text = latencyDetailText(plugin("b", 512, true), 48000.0);
    CHECK(text.find("10,7 ms") == 0);
    CHECK(text.find("var\xC3\xAD"
                    "a con el buffer") != std::string::npos);
    CHECK(latencyDetailText(plugin("c", -1), 48000.0) == "sin medir");
}

TEST_CASE("ws048 filter: the latency cap keeps only measured plugins at or under it", "[ws048][ui][latency]")
{
    const std::vector<PluginDescription> catalog = {plugin("cero", 0),      plugin("uno", 48),   plugin("dos", 96),
                                                    plugin("tres", 144),    plugin("diez", 480), plugin("veinte", 960),
                                                    plugin("incognita", -1)};
    LibraryPrefs prefs;
    LibraryFilter filter;
    CHECK_FALSE(filter.active());
    CHECK(filterPlugins(catalog, filter, prefs).size() == catalog.size()); // sin tope entra todo, también el "?"

    filter.maxLatencyMs = 1.0;
    CHECK(filter.active());
    CHECK(namesOf(catalog, filterPlugins(catalog, filter, prefs)) == std::vector<std::string>{"cero", "uno"});
    filter.maxLatencyMs = 3.0;
    CHECK(namesOf(catalog, filterPlugins(catalog, filter, prefs)) ==
          std::vector<std::string>{"cero", "dos", "tres", "uno"});
    filter.maxLatencyMs = 10.0;
    const auto upTo10 = namesOf(catalog, filterPlugins(catalog, filter, prefs));
    CHECK(std::find(upTo10.begin(), upTo10.end(), "diez") != upTo10.end());
    CHECK(std::find(upTo10.begin(), upTo10.end(), "veinte") == upTo10.end());
    CHECK(std::find(upTo10.begin(), upTo10.end(), "incognita") == upTo10.end()); // sin medir: no se puede garantizar
    CHECK(latencyFilterText(3.0) == "\xE2\x89\xA4 3,0 ms");
    CHECK(latencyFilterText(std::nullopt) == "Cualquiera");
}

TEST_CASE("ws048 sort: by latency ascending, unmeasured last, ties by name; the sort is not a filter",
          "[ws048][ui][latency]")
{
    const std::vector<PluginDescription> catalog = {plugin("zeta", 96), plugin("alfa", 96), plugin("lenta", 960),
                                                    plugin("incognita", -1), plugin("rapida", 0)};
    LibraryPrefs prefs;
    LibraryFilter filter;
    filter.sort = LibrarySort::Latency;
    CHECK_FALSE(filter.active());
    CHECK(namesOf(catalog, filterPlugins(catalog, filter, prefs)) ==
          std::vector<std::string>{"rapida", "alfa", "zeta", "lenta", "incognita"});
    filter.sort = LibrarySort::Name;
    CHECK(namesOf(catalog, filterPlugins(catalog, filter, prefs)) ==
          std::vector<std::string>{"alfa", "incognita", "lenta", "rapida", "zeta"});
}

TEST_CASE("ws048 insert: the warning appears only when the total passes the budget", "[ws048][ui][latency]")
{
    const auto fast = plugin("fast", 48);  // 1,0 ms
    const auto slow = plugin("slow", 101); // 2,1 ms

    auto under = checkInsertLatency(5.0f, 3.0, fast);
    CHECK(under.known);
    CHECK_FALSE(under.exceeds);
    CHECK(under.totalMs == Catch::Approx(4.0));
    CHECK(insertWarningText(under).empty());
    CHECK(insertPreviewText(under) == "Canal: 3,0 ms + 1,0 ms = 4,0 ms de 5,0 ms");

    auto over = checkInsertLatency(5.0f, 4.2, slow);
    CHECK(over.exceeds);
    CHECK(over.totalMs == Catch::Approx(4.2 + 101.0 / 48.0));
    CHECK(insertWarningText(over) == "Superar\xC3\xA1 el presupuesto de 5,0 ms: 6,3 ms");
    CHECK(insertPreviewText(over) == "Canal: 4,2 ms + 2,1 ms = 6,3 ms de 5,0 ms");

    // A la décima que se enseña: 5,04 ms contra 5,0 ms se ve como "5,0 ms", así que no avisa.
    CHECK_FALSE(checkInsertLatency(5.0f, 4.04, fast).exceeds);
    CHECK(checkInsertLatency(5.0f, 4.1, fast).exceeds); // 5,1 ms
}

TEST_CASE("ws048 insert: no budget, unmeasured plugin and replacing never confuse the check", "[ws048][ui][latency]")
{
    const auto slow = plugin("slow", 960);                     // 20,0 ms
    CHECK_FALSE(checkInsertLatency(0.0f, 50.0, slow).exceeds); // sin presupuesto no hay aviso
    CHECK(insertPreviewText(checkInsertLatency(0.0f, 50.0, slow)).empty());

    const auto unknown = plugin("incognita", -1);
    const auto unknownCheck = checkInsertLatency(5.0f, 50.0, unknown);
    CHECK_FALSE(unknownCheck.known);
    CHECK_FALSE(unknownCheck.exceeds); // no se puede avisar de lo que no se sabe
    CHECK(insertPreviewText(unknownCheck).empty());

    // Sustituir: el plugin que se va deja de contar.
    const auto swapped = checkInsertLatency(5.0f, 4.0, plugin("nuevo", 96), 3.0);
    CHECK(swapped.channelMs == Catch::Approx(1.0));
    CHECK(swapped.totalMs == Catch::Approx(3.0));
    CHECK_FALSE(swapped.exceeds);
    CHECK(checkInsertLatency(5.0f, 1.0, plugin("nuevo", 96), 3.0).channelMs == 0.0); // nunca negativo
}

TEST_CASE("ws048 chain: the channel latency for the budget leaves out the PDC compensation", "[ws048][ui][latency]")
{
    ChainState chain;
    chain.totalLatencyMs = 6.0f;
    chain.compensationMs = 4.0f;
    CHECK(channelOwnLatencyMs(chain) == Catch::Approx(2.0));
    chain.compensationMs = 9.0f; // dato incoherente: nunca negativa
    CHECK(channelOwnLatencyMs(chain) == 0.0);
}

TEST_CASE("ws048 bar: green up to 70 percent, amber up to 100, red above, always with words", "[ws048][ui][latency]")
{
    CHECK(budgetBar(0.0f, 3.0).level == BudgetLevel::None);
    CHECK(budgetBar(0.0f, 3.0).text.empty());

    const auto ok = budgetBar(5.0f, 3.4);
    CHECK(ok.level == BudgetLevel::Ok);
    CHECK(ok.text == "3,4 / 5,0 ms");
    CHECK(ok.word == "dentro");
    CHECK(ok.fraction == Catch::Approx(0.68f));

    const auto edge = budgetBar(5.0f, 3.5); // justo el 70 %
    CHECK(edge.level == BudgetLevel::Warning);
    CHECK(edge.word == "cerca del l\xC3\xADmite");

    CHECK(budgetBar(5.0f, 5.0).level == BudgetLevel::Warning); // llegar justo al presupuesto no lo supera
    const auto over = budgetBar(5.0f, 6.3);
    CHECK(over.level == BudgetLevel::Over);
    CHECK(over.word == "excede");
    CHECK(over.text == "6,3 / 5,0 ms");
    CHECK(over.fraction == 1.0f); // el relleno no se sale de la barra
    CHECK(budgetBar(5.0f, 0.0).text == "0,0 / 5,0 ms");
}

TEST_CASE("ws048 budget: the field offers fixed values and keeps an unusual current one", "[ws048][ui][latency]")
{
    CHECK(latencyBudgetChoices(0.0f) == std::vector<float>{0.0f, 2.0f, 3.0f, 5.0f, 8.0f, 10.0f});
    CHECK(latencyBudgetChoices(5.0f) == std::vector<float>{0.0f, 2.0f, 3.0f, 5.0f, 8.0f, 10.0f});
    CHECK(latencyBudgetChoices(6.5f) == std::vector<float>{0.0f, 2.0f, 3.0f, 5.0f, 6.5f, 8.0f, 10.0f});
    CHECK(latencyBudgetChoiceText(0.0f) == "Sin presupuesto");
    CHECK(latencyBudgetChoiceText(6.5f) == "6,5 ms");
}

TEST_CASE("ws048 mock: setLatencyBudgetMs validates the range, reports no change and is locked in SHOW",
          "[ws048][ui][mock]")
{
    auto engine = loadEngine();
    CHECK(engine->state().latencyBudgetMs == 0.0f);
    CHECK(engine->setLatencyBudgetMs(5.0f) == CommandResult::Ok);
    CHECK(engine->state().latencyBudgetMs == 5.0f);
    CHECK(engine->setLatencyBudgetMs(5.0f) == CommandResult::NoChange);
    CHECK(engine->setLatencyBudgetMs(-1.0f) == CommandResult::Invalid);
    CHECK(engine->setLatencyBudgetMs(1000.5f) == CommandResult::Invalid);
    CHECK(engine->state().latencyBudgetMs == 5.0f);

    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    CHECK(engine->setLatencyBudgetMs(8.0f) == CommandResult::Locked);
    CHECK(engine->state().latencyBudgetMs == 5.0f);
    REQUIRE(engine->setShowMode(false) == CommandResult::Ok);
    CHECK(engine->setLatencyBudgetMs(0.0f) == CommandResult::Ok);
    CHECK(engine->state().latencyBudgetMs == 0.0f);
}

TEST_CASE("ws048 policy: the budget is read-only in SHOW and the demo catalog mixes measured and unmeasured",
          "[ws048][ui][mock]")
{
    CHECK(isLockedByShowMode(RackCommand::SetLatencyBudget));
    CHECK_FALSE(ShowModePolicy{true}.isAllowed(RackCommand::SetLatencyBudget));
    CHECK(ShowModePolicy{false}.isAllowed(RackCommand::SetLatencyBudget));

    auto engine = loadEngine();
    int measured = 0;
    int unknown = 0;
    int varies = 0;
    for (const auto& p : engine->catalog())
    {
        (p.latencySamples48k >= 0 ? measured : unknown) += 1;
        varies += p.latencyVariesWithBuffer ? 1 : 0;
    }
    CHECK(measured > 10);
    CHECK(unknown > 0);
    CHECK(varies > 0);
}
