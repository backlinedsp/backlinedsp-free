// WS-230 (d): la marca «BACKLINE» + «DSP» atenuado de la barra superior (un solo origen para medir y dibujar, nunca
// recortada a los anchos mínimos de Escritorio y de Táctil) y los dos avisos nuevos en la shell (migración de datos e
// importación de una sesión antigua) sobre MockEngine. Widgets JUCE sin ventana; sin escritorio real, sin dispositivos
// y sin entrada simulada. Nombres de TEST_CASE sólo ASCII.

#include "AlertsProbe.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/RackBars.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/EngineNotices.h"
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

std::unique_ptr<MockEngine> makeEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error));
    return engine;
}

struct Rig
{
    explicit Rig(Density density = Density::Normal)
    {
        engine = makeEngine();
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        o.density = density;
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(1366, 768);
        shell->setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
        SettingsInfo info;
        info.appVersion = "0.10.0-beta.26";
        info.engineVersion = "0.10.0-beta.26";
        shell->setSettingsInfo(info);
        refresh();
    }
    void refresh()
    {
        now += 100;
        shell->refresh(now);
    }
    void dataNotice(const std::string& code, const std::string& text, const char* level)
    {
        CommandOutcome o;
        o.type = "notice";
        o.result = CommandResult::NoChange;
        o.errorCode = code;
        o.message = text;
        o.level = level;
        shell->showOutcome(o);
    }
    /// La lista de avisos (WS-253 a): la primera fila es la entrada más reciente (sin fallos que afecten al sonido).
    alertsprobe::AlertsProbe alerts()
    {
        return alertsprobe::AlertsProbe(*shell);
    }
    std::string firstKey()
    {
        return alerts().count() > 0 ? alerts().queue().items().at(0).key : std::string{};
    }
    std::string textOf(const std::string& key)
    {
        return alerts().textOf(key);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};

const std::string kMoved = "Tus ajustes, plugins y plantillas de Workstage se han movido a BacklineDSP. Workstage ya "
                           "no los encontrar\xC3\xA1.";

bool overlaps(const juce::Rectangle<int>& a, const juce::Rectangle<int>& b)
{
    return !a.isEmpty() && !b.isEmpty() && a.intersects(b);
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws230d topbar: the brand is measured on the text that is drawn and never clipped",
                 "[ws230][ws230d][topbar][widget]")
{
    auto engine = makeEngine();
    for (const bool show : {false, true})
    {
        (void)engine->setShowMode(
            show); // sin cambio (ya estaba así) devuelve NoChange: se comprueba el estado, no el resultado
        REQUIRE(engine->state().showMode == show);
        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
            for (const auto density : {Density::Normal, Density::Touch})
            {
                // Anchos mínimos de la ventana (Escritorio 1024, Táctil 1180) y algo más estrecho todavía.
                const int minimum = minimumWindowSize(density).width;
                for (const int width : {minimum, minimum - 128, minimum + 400})
                {
                    RackTopBar bar;
                    bar.setStyle(Theme(theme), density);
                    bar.setSize(width, RackTopBar::preferredHeight(density));
                    bar.setState(engine->state());
                    const auto& g = bar.titleGeometry();
                    INFO("show=" << show << " density=" << densityName(density) << " width=" << width);
                    if (width >= minimum)
                    {
                        // A los anchos mínimos reales la marca está siempre y entera.
                        REQUIRE_FALSE(g.brand.isEmpty());
                        CHECK(g.brand.getWidth() == bar.measureBrand().total());
                    }
                    else if (!g.brand.isEmpty()) // más estrecho: o entera o fuera, nunca recortada
                        CHECK(g.brand.getWidth() == bar.measureBrand().total());
                    CHECK_FALSE(overlaps(g.brand, g.name));
                    CHECK_FALSE(overlaps(g.brand, g.badge));
                    CHECK_FALSE(overlaps(g.name, g.badge));
                    if (!g.brand.isEmpty())
                        CHECK(bar.titleArea().contains(g.brand));
                }
            }
    }
}

TEST_CASE_METHOD(JuceFixture, "ws230d topbar: the brand has two tones in one font and no space between them",
                 "[ws230][ws230d][topbar][widget]")
{
    CHECK(std::string(RackTopBar::kBrandLight) == "BACKLINE");
    CHECK(std::string(RackTopBar::kBrandDim) == "DSP");
    RackTopBar bar;
    bar.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    bar.setSize(1280, RackTopBar::preferredHeight(Density::Normal));
    const auto m = bar.measureBrand();
    CHECK(m.light > 0);
    CHECK(m.dim > 0);
    CHECK(m.total() == m.light + m.dim + 2);
    CHECK(m.dim < m.light);
    // `fg3` (atenuado) es un token con contraste AA garantizado en los dos temas y distinto de `fg`.
    CHECK(darkTokens().fg3 != darkTokens().fg);
    CHECK(lightTokens().fg3 != lightTokens().fg);
}

TEST_CASE_METHOD(JuceFixture, "ws230d notice: the migration notice reaches the alerts list once",
                 "[ws230][ws230d][notices]")
{
    Rig rig;
    CHECK(rig.alerts().count() == 0);
    rig.dataNotice("data.migrated", kMoved, "info");
    rig.refresh();
    CHECK(rig.firstKey() == kKeyDataMigration);
    CHECK(rig.textOf(kKeyDataMigration) == kMoved);
    CHECK(rig.alerts().state().look == AlertsLook::Amber); // un suceso que el usuario no provocó enciende el indicador
    CHECK_FALSE(rig.shell->noticeVisible());               // y no sale en la línea de motivo
    // Llega por la segunda vía o el motor lo repite al reconectar: no se duplica ni se pila.
    rig.dataNotice("data.migrated", kMoved, "info");
    rig.refresh();
    CHECK(rig.alerts().count() == 1);
    CHECK(rig.shell->noticeCenter().size() == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws230d notice: partial and postponed variants use the same slot and warn",
                 "[ws230][ws230d][notices]")
{
    Rig rig;
    rig.dataNotice("data.migrationPostponed",
                   "Workstage sigue abierto: ci\xC3\xA9rralo y vuelve a abrir BacklineDSP para traer tus ajustes.",
                   "warning");
    rig.refresh();
    CHECK(rig.firstKey() == kKeyDataMigration);
    CHECK(rig.textOf(kKeyDataMigration).rfind("Workstage sigue abierto", 0) == 0);
    REQUIRE(rig.shell->noticeCenter().find(kKeyDataMigration) != nullptr);
    CHECK(rig.shell->noticeCenter().find(kKeyDataMigration)->warning);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws230d notice: opening an old session shows the import notice once and saving removes it",
                 "[ws230][ws230d][notices]")
{
    Rig rig;
    rig.engine->setSessionInfo(false, "C:/Users/a/Documents/BacklineDSP/Gira.backline", false);
    rig.engine->setSessionImportedFrom("C:/Users/a/Documents/Workstage/Gira.wstage");
    rig.refresh();
    CHECK(rig.firstKey() == kKeySessionImport);
    CHECK(rig.textOf(kKeySessionImport) == textSessionImported("C:/Users/a/Documents/BacklineDSP/Gira.backline"));
    CHECK(rig.textOf(kKeySessionImport).find("\xC2\xABGira.backline\xC2\xBB") != std::string::npos);
    CHECK(rig.textOf(kKeySessionImport).find("El archivo .wstage original no se modifica.") != std::string::npos);

    // Refrescos siguientes: sigue siendo uno solo.
    rig.refresh();
    rig.refresh();
    CHECK(rig.alerts().count() == 1);

    // Guardar: el motor deja `importedFrom` vacío y el aviso se va.
    rig.engine->setSessionImportedFrom("");
    rig.refresh();
    CHECK(rig.alerts().count() == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws230d notice: both notices coexist in the list, the latest one first",
                 "[ws230][ws230d][notices]")
{
    Rig rig;
    rig.engine->setSessionInfo(false, "C:/a/Gira.backline", false);
    rig.engine->setSessionImportedFrom("C:/b/Gira.wstage");
    rig.refresh();
    rig.dataNotice("data.migrated", kMoved, "info");
    rig.refresh();
    CHECK(rig.firstKey() == kKeyDataMigration); // la que llegó después va primera (lo más reciente arriba)
    CHECK(rig.alerts().has(kKeySessionImport));
    CHECK(rig.shell->noticeCenter().size() == 2);
    CHECK(rig.alerts().count() == 2);
}
