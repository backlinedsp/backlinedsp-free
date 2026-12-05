// WS-048 (b): latencia en la interfaz con widgets JUCE sin ventana, conectada a MockEngine: etiqueta/filtro/orden y
// confirmación al insertar en la biblioteca, campo del presupuesto en I/O, barra de presupuesto en Cadena y el aviso
// del motor en la shell. Sólo ASCII en los nombres de los casos (ctest/Windows).

#include "ChainTestSupport.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/IoView.h"
#include "backlinedsp/ui/PluginLibraryView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::unique_ptr<MockEngine> loadEngine(MockScenario scenario = MockScenario::FixtureOnly)
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, scenario, EditionLimits::unlimited(), engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}

struct LibraryScreen
{
    explicit LibraryScreen(MockEngine& e, Density d = Density::Normal) : engine(e), view(e, e, prefs)
    {
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(1280, 720);
        engine.setLibraryListener([this] { view.refresh(); });
        engine.setListener([this](const RackChange&) { view.refresh(); });
        view.onResult = [this](CommandResult r, const juce::String& text)
        {
            last = r;
            if (text.isNotEmpty())
                okText = text;
        };
        view.onStatus = [this](const juce::String& s, NoticeClass) { status = s; };
        view.refresh();
    }
    ~LibraryScreen()
    {
        engine.setLibraryListener({});
        engine.setListener({});
    }
    int rowOf(const std::string& name) const
    {
        for (int i = 0; i < view.rowCount(); ++i)
            if (const auto* p = view.rowPlugin(i); p != nullptr && p->ref.name == name)
                return i;
        return -1;
    }
    int plugins() const
    {
        return engine.state().usage.pluginInstances.used;
    }
    MockEngine& engine;
    LibraryPrefs prefs;
    PluginLibraryView view;
    CommandResult last = CommandResult::Ok;
    juce::String okText, status;
};

void click(WsButton& b)
{
    REQUIRE(b.onClick);
    b.onClick();
}

WsButton& chipText(PluginLibraryView& view, const char* text)
{
    auto* chip = view.chipByText(juce::String::fromUTF8(text));
    REQUIRE(chip != nullptr);
    return *chip;
}

// Plugins de la demostración: "Afinador Vocal" mide 2048 muestras (42,7 ms) y "Medidor LUFS" no se pudo medir.
constexpr const char* kSlow = "Afinador Vocal";
constexpr const char* kFast = "Controlador de Ganancia";
constexpr const char* kUnknown = "Medidor LUFS";
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws048b library: the latency chips cap the list and a second tap lifts the cap",
                 "[ws048b][ui][library][widget]")
{
    auto engine = loadEngine();
    LibraryScreen s(*engine);
    const int total = s.view.rowCount();

    click(chipText(s.view, "\xE2\x89\xA4 3,0 ms"));
    REQUIRE(s.view.filter().maxLatencyMs.has_value());
    CHECK(*s.view.filter().maxLatencyMs == 3.0);
    CHECK(s.view.rowCount() > 0);
    CHECK(s.view.rowCount() < total);
    for (int i = 0; i < s.view.rowCount(); ++i)
    {
        const auto ms = pluginLatencyMs(*s.view.rowPlugin(i));
        REQUIRE(ms.has_value()); // los "?" no pasan un tope
        CHECK(*ms <= 3.0);
    }
    CHECK(s.view.pluginsTabButton().text().contains(" de ")); // "Plugins (n de total)"
    CHECK(s.view.clearFiltersButton().isVisible());

    click(chipText(s.view, "\xE2\x89\xA4 3,0 ms")); // otra vez: quita el tope
    CHECK_FALSE(s.view.filter().maxLatencyMs.has_value());
    CHECK(s.view.rowCount() == total);

    click(chipText(s.view, "\xE2\x89\xA4 1,0 ms"));
    const int upTo1 = s.view.rowCount();
    click(chipText(s.view, "Cualquiera"));
    CHECK_FALSE(s.view.filter().maxLatencyMs.has_value());
    CHECK(s.view.rowCount() == total);
    CHECK(upTo1 < total);
}

TEST_CASE_METHOD(JuceFixture, "ws048b library: sorting by latency puts the fastest first and the unmeasured last",
                 "[ws048b][ui][library][widget]")
{
    auto engine = loadEngine();
    LibraryScreen s(*engine);
    click(chipText(s.view, "Latencia"));
    REQUIRE(s.view.filter().sort == LibrarySort::Latency);
    CHECK_FALSE(s.view.filter().active()); // ordenar no es filtrar
    CHECK_FALSE(s.view.clearFiltersButton().isVisible());

    int previous = -1;
    bool seenUnknown = false;
    for (int i = 0; i < s.view.rowCount(); ++i)
    {
        const int samples = s.view.rowPlugin(i)->latencySamples48k;
        if (samples < 0)
            seenUnknown = true;
        else
        {
            CHECK_FALSE(seenUnknown); // ningún medido después de un "?"
            CHECK(samples >= previous);
            previous = samples;
        }
    }
    CHECK(seenUnknown);
    CHECK(s.view.rowPlugin(0)->latencySamples48k == 0);

    // "Quitar filtros" no devuelve el orden por nombre: el orden lo eligió el usuario aparte.
    click(chipText(s.view, "\xE2\x89\xA4 3,0 ms"));
    click(s.view.clearFiltersButton());
    CHECK(s.view.filter().sort == LibrarySort::Latency);
    click(chipText(s.view, "Nombre"));
    CHECK(s.view.filter().sort == LibrarySort::Name);
}

TEST_CASE_METHOD(JuceFixture, "ws048b library: over the budget the first tap asks and the second adds",
                 "[ws048b][ui][library][widget]")
{
    auto engine = loadEngine();
    REQUIRE(engine->setLatencyBudgetMs(1.0f) == CommandResult::Ok);
    LibraryScreen s(*engine);
    s.view.selectRow(s.rowOf(kSlow));
    REQUIRE(s.view.selectedPlugin() != nullptr);
    CHECK(s.view.insertCheck().exceeds);
    CHECK(insertWarningText(s.view.insertCheck()).find("Superar\xC3\xA1 el presupuesto de 1,0 ms") == 0);
    const int before = s.plugins();

    s.view.chooseSelected();
    CHECK(s.view.confirmingInsert());
    CHECK(s.plugins() == before); // todavía no se añadió nada
    CHECK(s.view.cancelInsertButton().isVisible());
    CHECK(s.view.chooseButton().text().contains("de todos modos"));
    CHECK(s.status.contains("Superar\xC3\xA1 el presupuesto"));

    s.view.chooseSelected();
    CHECK_FALSE(s.view.confirmingInsert());
    CHECK(s.plugins() == before + 1);
    CHECK(s.last == CommandResult::Ok);
    CHECK(s.okText.contains(kSlow));
    CHECK_FALSE(s.view.cancelInsertButton().isVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws048b library: cancelling, changing row, channel or filter drops the confirmation",
                 "[ws048b][ui][library][widget]")
{
    auto engine = loadEngine();
    REQUIRE(engine->setLatencyBudgetMs(1.0f) == CommandResult::Ok);
    LibraryScreen s(*engine);
    const int before = s.plugins();

    s.view.selectRow(s.rowOf(kSlow));
    s.view.chooseSelected();
    REQUIRE(s.view.confirmingInsert());
    click(s.view.cancelInsertButton());
    CHECK_FALSE(s.view.confirmingInsert());
    CHECK_FALSE(s.view.cancelInsertButton().isVisible());
    CHECK(s.plugins() == before);
    CHECK(s.view.chooseButton().text().contains("de todos modos") == false);

    s.view.chooseSelected(); // se vuelve a pedir
    REQUIRE(s.view.confirmingInsert());
    s.view.selectRow(s.rowOf("Armonizador")); // otra fila
    CHECK_FALSE(s.view.confirmingInsert());

    s.view.chooseSelected();
    REQUIRE(s.view.confirmingInsert());
    s.view.stepBrowseChannel(1); // otro canal
    CHECK_FALSE(s.view.confirmingInsert());

    s.view.chooseSelected();
    REQUIRE(s.view.confirmingInsert());
    s.view.setQuery("afinador"); // otro filtro
    CHECK_FALSE(s.view.confirmingInsert());
    CHECK(s.plugins() == before);
}

TEST_CASE_METHOD(JuceFixture, "ws048b library: no confirmation without budget, under it or with unmeasured latency",
                 "[ws048b][ui][library][widget]")
{
    auto engine = loadEngine();
    LibraryScreen s(*engine);
    int expected = s.plugins();

    // Sin presupuesto (0) el plugin más lento entra de una vez.
    s.view.selectRow(s.rowOf(kSlow));
    CHECK_FALSE(s.view.insertCheck().exceeds);
    s.view.chooseSelected();
    CHECK_FALSE(s.view.confirmingInsert());
    CHECK(s.plugins() == ++expected);

    // Con un presupuesto holgado tampoco hay aviso.
    REQUIRE(engine->setLatencyBudgetMs(1000.0f) == CommandResult::Ok);
    s.view.selectRow(s.rowOf(kFast));
    s.view.chooseSelected();
    CHECK_FALSE(s.view.confirmingInsert());
    CHECK(s.plugins() == ++expected);

    // Un plugin sin latencia medida no se puede juzgar: se añade aunque el presupuesto sea mínimo.
    REQUIRE(engine->setLatencyBudgetMs(1.0f) == CommandResult::Ok);
    s.view.selectRow(s.rowOf(kUnknown));
    CHECK_FALSE(s.view.insertCheck().known);
    s.view.chooseSelected();
    CHECK_FALSE(s.view.confirmingInsert());
    CHECK(s.plugins() == ++expected);
}

TEST_CASE_METHOD(JuceFixture, "ws048b library: in SHOW mode nothing asks and the load stays locked",
                 "[ws048b][ui][library][widget]")
{
    auto engine = loadEngine();
    REQUIRE(engine->setLatencyBudgetMs(1.0f) == CommandResult::Ok);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    LibraryScreen s(*engine);
    const int before = s.plugins();
    s.view.selectRow(s.rowOf(kSlow));
    s.view.chooseSelected();
    CHECK_FALSE(s.view.confirmingInsert());
    CHECK(s.last == CommandResult::Locked);
    CHECK(s.plugins() == before);
}

TEST_CASE_METHOD(JuceFixture, "ws048b library: the cancel button and the chips meet the touch target in both densities",
                 "[ws048b][ui][library][touch]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        auto engine = loadEngine();
        REQUIRE(engine->setLatencyBudgetMs(1.0f) == CommandResult::Ok);
        LibraryScreen s(*engine, d);
        const int minimum = d == Density::Touch ? 56 : 44;
        s.view.selectRow(s.rowOf(kSlow));
        s.view.chooseSelected();
        REQUIRE(s.view.confirmingInsert());
        CHECK(s.view.cancelInsertButton().getHeight() >= minimum);
        CHECK(s.view.chooseButton().getHeight() >= minimum);
        CHECK(s.view.cancelInsertButton().getBottom() <= s.view.chooseButton().getY()); // apilados, sin solaparse
        for (const auto* text : {"Latencia", "Nombre", "Cualquiera", "\xE2\x89\xA4 1,0 ms", "\xE2\x89\xA4 10,0 ms"})
        {
            const auto& chip = chipText(s.view, text);
            CHECK(chip.getHeight() >= minimum);
            CHECK(chip.getWidth() >= minimum);
        }
    }
}

TEST_CASE_METHOD(JuceFixture, "ws048b io: the budget field offers fixed values and writes the chosen one",
                 "[ws048b][ui][io][widget]")
{
    auto engine = loadEngine(MockScenario::Demo);
    IoView view(*engine, nullptr);
    view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    view.setSize(1280, 720);
    CommandResult last = CommandResult::Ok;
    view.onResult = [&](CommandResult r, const juce::String&) { last = r; };
    engine->setListener([&](const RackChange&) { view.refresh(); });
    view.refresh();

    REQUIRE(view.budgetChipCount() == 6);
    const auto chipOf = [&](const char* text) -> WsButton*
    {
        for (int i = 0; i < view.budgetChipCount(); ++i)
            if (view.budgetChip(i)->text() == juce::String::fromUTF8(text))
                return view.budgetChip(i);
        return nullptr;
    };
    REQUIRE(chipOf("Sin presupuesto") != nullptr);
    CHECK(chipOf("Sin presupuesto")->isSelected()); // por defecto: sin presupuesto
    REQUIRE(chipOf("5,0 ms") != nullptr);
    click(*chipOf("5,0 ms"));
    CHECK(engine->state().latencyBudgetMs == 5.0f);
    CHECK(last == CommandResult::Ok);
    CHECK(chipOf("5,0 ms")->isSelected());
    CHECK_FALSE(chipOf("Sin presupuesto")->isSelected());

    click(*chipOf("Sin presupuesto"));
    CHECK(engine->state().latencyBudgetMs == 0.0f);

    // Un valor que llegó de otro sitio (CLI, otra UI) y no está en la lista se muestra como una opción más.
    REQUIRE(engine->setLatencyBudgetMs(6.5f) == CommandResult::Ok);
    CHECK(view.budgetChipCount() == 7);
    REQUIRE(chipOf("6,5 ms") != nullptr);
    CHECK(chipOf("6,5 ms")->isSelected());
    engine->setListener({});
}

TEST_CASE_METHOD(JuceFixture, "ws048b io: the budget is read-only in SHOW and the chips meet the touch target",
                 "[ws048b][ui][io][touch]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        auto engine = loadEngine(MockScenario::Demo);
        IoView view(*engine, nullptr);
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(1280, 720);
        CommandResult last = CommandResult::Ok;
        view.onResult = [&](CommandResult r, const juce::String&) { last = r; };
        engine->setListener([&](const RackChange&) { view.refresh(); });
        REQUIRE(engine->setLatencyBudgetMs(3.0f) == CommandResult::Ok);
        view.refresh();
        const int minimum = d == Density::Touch ? 56 : 44;
        for (int i = 0; i < view.budgetChipCount(); ++i)
        {
            CHECK(view.budgetChip(i)->getHeight() >= minimum);
            CHECK(view.budgetChip(i)->getWidth() >= minimum);
        }

        REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
        for (int i = 0; i < view.budgetChipCount(); ++i)
            if (view.budgetChip(i)->text() == "8,0 ms")
                click(*view.budgetChip(i));
        CHECK(last == CommandResult::Locked);
        CHECK(engine->state().latencyBudgetMs == 3.0f);
        engine->setListener({});
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws048b chain: the budget bar goes green, amber and red with words and is hidden without budget",
                 "[ws048b][ui][chain][widget]")
{
    using namespace chain_test;
    auto engine = std::make_unique<MockEngine>(makeSession(), EditionLimits::unlimited());
    ChainView view(*engine);
    view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    view.setSize(1280, 720);
    engine->setListener([&](const RackChange&) { view.refresh(); });
    view.setChannel(ch(1)); // EQ voz 0,4 ms + Comp voz 0,8 ms = 1,2 ms en el mock
    REQUIRE(view.state().totalLatencyMs == Catch::Approx(1.2f).margin(0.05)); // 19 + 38 muestras a 48 kHz

    CHECK(view.budget().level == BudgetLevel::None);
    CHECK(view.budgetBounds().isEmpty());

    REQUIRE(engine->setLatencyBudgetMs(5.0f) == CommandResult::Ok);
    CHECK(view.budget().level == BudgetLevel::Ok);
    CHECK(view.budget().text == "1,2 / 5,0 ms");
    CHECK_FALSE(view.budgetBounds().isEmpty());

    REQUIRE(engine->setLatencyBudgetMs(1.5f) == CommandResult::Ok); // 80 %
    CHECK(view.budget().level == BudgetLevel::Warning);
    CHECK(view.budget().word == "cerca del l\xC3\xADmite");

    REQUIRE(engine->setLatencyBudgetMs(1.0f) == CommandResult::Ok);
    CHECK(view.budget().level == BudgetLevel::Over);
    CHECK(view.budget().word == "excede");
    CHECK(view.budget().fraction == 1.0f);

    REQUIRE(engine->setLatencyBudgetMs(0.0f) == CommandResult::Ok);
    CHECK(view.budget().level == BudgetLevel::None);
    engine->setListener({});
}

TEST_CASE_METHOD(JuceFixture,
                 "ws048b shell: the engine notice about a latency mismatch goes to the alerts list as a warning",
                 "[ws048b][ui][shell][widget]")
{
    auto engine = loadEngine(MockScenario::Demo);
    AppShellOptions options;
    options.animate = false;
    options.autoRefresh = false;
    AppShell shell(*engine, options);
    shell.setSize(1280, 760);
    shell.refresh(0);

    CommandOutcome empty;
    empty.type = "notice";
    empty.result = CommandResult::NoChange;
    shell.showOutcome(empty); // un aviso sin texto no enseña nada
    CHECK_FALSE(shell.noticeVisible());
    CHECK(shell.noticeCenter().size() == 0);

    CommandOutcome notice;
    notice.type = "notice";
    notice.result = CommandResult::NoChange;
    notice.errorCode = "plugin.latencyDiffers";
    notice.message = "pl3 (EQ): la latencia real es de 32 muestras y el catalogo anunciaba 500.";
    shell.showOutcome(notice);
    // WS-253 (a): un aviso del motor que el usuario no provocó va a la LISTA (indicador en ámbar), no a la línea de
    // motivo.
    CHECK_FALSE(shell.noticeVisible());
    const auto* entry = shell.noticeCenter().find("engine.notice.plugin.latencyDiffers");
    REQUIRE(entry != nullptr);
    CHECK(entry->text == notice.message);
    CHECK(entry->warning);
    CHECK_FALSE(entry->affectsSound);
    CHECK(shell.noticeCenter().state().look == AlertsLook::Amber);
    CHECK_FALSE(shell.alertListOpen()); // y la lista no se abre sola
}
