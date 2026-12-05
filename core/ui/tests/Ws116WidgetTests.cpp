// WS-116 (b): los cinco temas en la app. Sin ventanas en el escritorio (todo se construye y pinta fuera de pantalla),
// sin dispositivos reales y sin entrada simulada del sistema: los clics llaman a los mismos manejadores que un toque.
// Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/BigMeter.h"
#include "backlinedsp/ui/DesignGallery.h"
#include "backlinedsp/ui/PluginCard.h"
#include "backlinedsp/ui/RackDemo.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "protocol/Env.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <set>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::unique_ptr<MockEngine> makeMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(std::filesystem::path(BACKLINEDSP_RACK_FIXTURE), MockScenario::Demo, kReferenceLimits,
                                 engine, error));
    return engine;
}

AppShellOptions options(Density density, ThemeMode theme)
{
    AppShellOptions o;
    o.density = density;
    o.theme = theme;
    o.animate = false;
    o.autoRefresh = false;
    return o;
}

struct Rig
{
    std::unique_ptr<MockEngine> mock = makeMock();
    AppShell shell;
    std::vector<Appearance> chosen;
    juce::uint32 now = 1000;

    explicit Rig(Density density = Density::Normal, ThemeMode theme = ThemeMode::Estudio)
        : shell(*mock, options(density, theme))
    {
        shell.setSize(1280, 760);
        shell.onAppearanceChanged = [this](Appearance a) { chosen.push_back(a); };
        shell.refresh(now);
    }
    void tick()
    {
        now += 100;
        shell.refresh(now);
    }
};

juce::uint32 pixel(const juce::Image& image, int x, int y)
{
    return image.getPixelAt(x, y).getARGB();
}

int transitionsInColumn(const juce::Image& image, int x)
{
    int n = 0;
    for (int y = 1; y < image.getHeight(); ++y)
        if (pixel(image, x, y) != pixel(image, x, y - 1))
            ++n;
    return n;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws116 settings: five theme buttons switch the whole app at once", "[ws116][settings]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        Rig rig(density, ThemeMode::Estudio);
        rig.shell.openSettings(SettingsSection::Appearance);
        auto& settings = rig.shell.settings();
        rig.tick();
        for (const auto mode : kAllThemes)
        {
            REQUIRE(settings.themeButton(mode) != nullptr);
            CHECK(settings.themeButton(mode)->getHeight() >= (density == Density::Touch ? 56 : 44));
            CHECK(settings.themeButton(mode)->getWidth() >= 44);
        }
        CHECK(settings.themeButton(ThemeMode::Estudio)->isSelected());

        std::size_t reported = 0;
        for (const auto mode :
             {ThemeMode::Escenario, ThemeMode::Consola, ThemeMode::Light, ThemeMode::Dark, ThemeMode::Estudio})
        {
            settings.themeButton(mode)->onClick();
            ++reported;
            CHECK(rig.shell.appearance().theme == mode);
            CHECK(rig.shell.rack().themeMode() == mode);        // el Rack ya cambió, sin reiniciar
            CHECK(rig.shell.settings().theme().mode() == mode); // y la propia pantalla de Ajustes
            REQUIRE(rig.chosen.size() == reported);
            CHECK(rig.chosen.back().theme == mode);      // se guarda en ui-prefs.json
            CHECK(rig.chosen.back().density == density); // conserva la densidad elegida
            rig.tick();
            for (const auto other : kAllThemes)
                CHECK(settings.themeButton(other)->isSelected() == (other == mode));
        }
    }
}

TEST_CASE_METHOD(JuceFixture, "ws116 hot switch: changing theme repaints the app in a fraction of a second",
                 "[ws116][settings][measure]")
{
    Rig rig(Density::Touch, ThemeMode::Estudio);
    rig.shell.openSettings(SettingsSection::Appearance);
    rig.tick();
    double worst = 0.0;
    for (int round = 0; round < 3; ++round)
        for (const auto mode : kAllThemes)
        {
            const auto t0 = std::chrono::steady_clock::now();
            rig.shell.rack().setThemeMode(mode);
            rig.shell.settings().themeButton(mode)->onClick();
            rig.tick();
            const auto img = rig.shell.createComponentSnapshot(rig.shell.getLocalBounds(), true, 1.0f);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            worst = std::max(worst, ms);
            CHECK(img.isValid());
        }
    CHECK(worst < 2000.0); // cota holgada; la medida real se guarda en la evidencia
}

TEST_CASE_METHOD(JuceFixture, "ws116 session colours: the strip paints the saved channel colour in every theme",
                 "[ws116][session]")
{
    Rig rig(Density::Normal, ThemeMode::Estudio);
    const std::uint32_t expect[4] = {0xFFE0A030, 0xFF30A0E0, 0xFF60C060, 0xFFA060E0}; // los de la sesión del fixture
    for (const auto mode : kAllThemes)
    {
        rig.shell.rack().setThemeMode(mode);
        rig.tick();
        INFO(themeName(mode));
        for (int i = 0; i < 4; ++i)
        {
            auto* column = rig.shell.rack().column(i);
            REQUIRE(column != nullptr);
            const auto img = column->createComponentSnapshot(column->getLocalBounds(), true, 1.0f);
            // WS-180 (c): el color del canal es ahora el fondo del bloque inverso del número (arriba a la izquierda,
            // bajo el borde de 2 px), no la barra de 4 px de arriba.
            const int x = 4;
            const int y = column->metrics().channelBar + 4;
            CHECK(pixel(img, x, y) == expect[i]);
        }
    }
}

TEST_CASE_METHOD(JuceFixture, "ws116 finish: card borders follow the theme (none, 1 px or 2 px)", "[ws116][finish]")
{
    struct Row
    {
        ThemeMode mode;
        std::uint32_t edge; // color del pixel del borde izquierdo, a media altura
    };
    const Row rows[] = {
        {ThemeMode::Dark, tokensFor(ThemeMode::Dark).line},
        {ThemeMode::Light, tokensFor(ThemeMode::Light).line},
        {ThemeMode::Estudio, tokensFor(ThemeMode::Estudio).surface2}, // sin borde: relleno de la tarjeta
        {ThemeMode::Escenario, tokensFor(ThemeMode::Escenario).lineStrong},
        {ThemeMode::Consola, tokensFor(ThemeMode::Consola).line}};
    for (const auto& row : rows)
    {
        PluginCard card;
        card.setStyle(row.mode, Density::Normal, TextScale::Normal);
        card.setForm(CardForm::Full);
        PluginCardModel pm;
        pm.name = "EQ voz";
        pm.format = "VST3";
        pm.vendor = "Eclipse";
        pm.latencyMs = 0.4;
        pm.state = CardState::Active;
        pm.activityDb = -18.0f;
        card.setModel(pm);
        card.setSize(300, PluginCard::heightFor(card.metrics(), CardForm::Full));
        const auto img = card.createComponentSnapshot(card.getLocalBounds(), true, 1.0f);
        INFO(themeName(row.mode));
        CHECK(pixel(img, 0, img.getHeight() / 2) == row.edge);
        if (finishFor(row.mode).cardBorderPx >= 2)
            CHECK(pixel(img, 1, img.getHeight() / 2) == row.edge);
        // El radio sale del tema: la esquina exterior está sin pintar (transparente) en todos.
        CHECK(card.metrics().radiusCard == (finishFor(row.mode).radiusCard > 0 ? finishFor(row.mode).radiusCard : 8));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws116 finish: the segmented meter shows a grid and Escenario does not",
                 "[ws116][finish]")
{
    const auto run = [](ThemeMode mode)
    {
        BigMeter meter;
        meter.setStyle(mode, Density::Normal, TextScale::Normal);
        meter.setLevels({-6.0f, -9.0f});
        meter.setHoldDb(-6.0f);
        meter.setSize(meter.preferredWidth() + 20, 300);
        const auto img = meter.createComponentSnapshot(meter.getLocalBounds(), true, 1.0f);
        return transitionsInColumn(img, img.getWidth() / 2);
    };
    // WS-180 (c): los dos clásicos también son segmentados (3 px + 1 px de hueco, como la maqueta A); el continuo es
    // Escenario.
    const int continuous = run(ThemeMode::Escenario);
    CHECK(run(ThemeMode::Dark) > continuous + 10);
    CHECK(run(ThemeMode::Light) > continuous + 10);
    CHECK(run(ThemeMode::Estudio) > continuous + 10);
    CHECK(run(ThemeMode::Consola) > continuous + 10);
}

TEST_CASE_METHOD(JuceFixture, "ws116 gallery: the Themes page shows five rows and passes the audit in every density",
                 "[ws116][gallery]")
{
    for (const auto density : {Density::Compact, Density::Normal, Density::Touch})
        for (const auto scale : {TextScale::Normal, TextScale::XLarge})
            for (const auto pageMode : kAllThemes)
            {
                DesignGallery gallery;
                gallery.setStyle(pageMode, density, scale);
                gallery.setPage(DesignPage::Themes);
                gallery.setSize(1280, 800);
                INFO(themeName(pageMode) << " / " << static_cast<int>(density) << " / " << static_cast<int>(scale));
                CHECK(gallery.contentHeight() > 5 * 150);
                const auto items = gallery.auditedComponents();
                CHECK(items.size() >= 5 * 9); // 2 tarjetas, 5 botones, 2 medidores y un fader por tema
                std::set<std::uint32_t> surfaces;
                for (std::size_t i = 0; i < items.size(); ++i)
                {
                    auto* a = items[i];
                    surfaces.insert(a->tokens().surface);
                    const auto ra = gallery.getLocalArea(a, a->getLocalBounds());
                    CHECK(ra.getX() >= 0);
                    CHECK(ra.getRight() <= gallery.getWidth());
                    CHECK(a->contentFits());
                    if (!a->isInteractive())
                        continue;
                    CHECK(a->getWidth() >= a->minTouchSide());
                    CHECK(a->getHeight() >= a->minTouchSide());
                    for (std::size_t j = i + 1; j < items.size(); ++j)
                    {
                        auto* b = items[j];
                        if (!b->isInteractive() || a->isParentOf(b) || b->isParentOf(a))
                            continue;
                        const auto inter = ra.getIntersection(gallery.getLocalArea(b, b->getLocalBounds()));
                        CHECK((inter.isEmpty() || inter.getWidth() <= 1 || inter.getHeight() <= 1));
                    }
                }
                // Cada fila lleva su tema aunque la galería tenga otro: salen las superficies de los cinco.
                CHECK(surfaces.size() == 5);
                gallery.setSize(1280, std::max(gallery.contentHeight(), 200));
                CHECK(gallery.createComponentSnapshot(gallery.getLocalBounds(), true, 1.0f).isValid());
            }
}

// WS-251: la demostracion del Rack (`--rack-demo` sin `--session`) lleva la sesion de ejemplo incrustada en el binario:
// carga sin ningun archivo ni ruta del equipo de compilacion. Sin ventana (el componente no se anade al escritorio),
// con los datos del usuario aislados dentro del repositorio (RackDemo le da la carpeta de datos a la biblioteca de
// plugins).
TEST_CASE("ws251 rack demo loads the embedded example session without any file", "[ws251][ui]")
{
    JuceFixture juce;
    const auto repoRoot =
        std::filesystem::path(BACKLINEDSP_RACK_FIXTURE).parent_path().parent_path().parent_path().parent_path();
    const auto dataDir = repoRoot / "build" / "tmp-ws-251" / "data";
    std::filesystem::create_directories(dataDir);
    const auto previous = getEnv("BACKLINEDSP_DATA_DIR");
    setEnv("BACKLINEDSP_DATA_DIR", dataDir.string());

    RackDemoOptions embedded;
    embedded.animate = false;
    embedded.realDevices = false;
    {
        RackDemo demo(embedded);
        REQUIRE(demo.engine() != nullptr);
        REQUIRE(demo.view() != nullptr);
        const auto& channels = demo.engine()->state().channels;
        REQUIRE(channels.size() >= 4); // los 4 del fixture; el escenario Demo puede anadir mas
        CHECK(channels[0].name == "Voz principal");
        CHECK(channels[1].name == "Voz 2");
        CHECK(channels[2].name == "Bajo DI");
        CHECK(channels[3].name == "Bus FX");
    }

    // Control negativo: con una ruta que no existe (`--session`) la demo no carga nada.
    RackDemoOptions missing = embedded;
    missing.sessionPath = juce::String((dataDir / "no-existe.backline").string());
    {
        RackDemo demo(missing);
        CHECK(demo.engine() == nullptr);
    }

    if (previous.empty())
        unsetEnv("BACKLINEDSP_DATA_DIR");
    else
        setEnv("BACKLINEDSP_DATA_DIR", previous);
}
