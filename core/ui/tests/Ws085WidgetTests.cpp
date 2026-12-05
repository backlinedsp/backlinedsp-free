// WS-085: selector de tamaño de texto en Ajustes › Apariencia, aplicación en caliente y auditoría de solapes en las
// pantallas principales (Normal y Táctil × 3 escalas, a la ventana mínima). AppShell sobre el motor simulado: sin
// ventanas reales, sin dispositivos, sin entrada simulada. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/AppRoot.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/WindowLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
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

// Deja el tamaño de texto del proceso como estaba al salir de cada test.
struct ScaleGuard
{
    ~ScaleGuard()
    {
        setCurrentTextScale(TextScale::Normal);
    }
};

std::unique_ptr<MockEngine> makeMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline",
                                 MockScenario::Demo, kReferenceLimits, engine, error));
    return engine;
}

AppShellOptions options(Density density, TextScale scale)
{
    AppShellOptions o;
    o.density = density;
    o.textScale = scale;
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

    Rig(Density density, TextScale scale, int w, int h) : shell(*mock, options(density, scale))
    {
        shell.setSize(w, h);
        shell.onAppearanceChanged = [this](Appearance a) { chosen.push_back(a); };
        shell.refresh(now);
    }
};

// La shell raíz nunca se muestra en el escritorio, así que su propia visibilidad no cuenta.
bool effectivelyVisible(const juce::Component* c, const juce::Component* root)
{
    for (; c != nullptr && c != root; c = c->getParentComponent())
        if (!c->isVisible())
            return false;
    return true;
}

// WS-091: la auditoría cubre los botones v1 (`WsButton`) y los v2 (`IconButton`: las barras del Rack y de la pantalla
// de plugin ya son v2). Un botón v2 con texto "cabe" cuando `contentFits()`; sin texto sólo cuenta para los solapes.
struct Found
{
    juce::Component* button;
    juce::String text;
    bool textFits;
    juce::Rectangle<int> area; // parte visible, en coordenadas de la shell
};

// Parte visible del botón: se recorta con los límites de cada ancestro (contenido desplazado fuera de su vista).
juce::Rectangle<int> visibleArea(AppShell& shell, juce::Component& b)
{
    auto area = shell.getLocalArea(&b, b.getLocalBounds());
    for (auto* p = b.getParentComponent(); p != nullptr && p != &shell; p = p->getParentComponent())
        area = area.getIntersection(shell.getLocalArea(p, p->getLocalBounds()));
    return area;
}

void collect(AppShell& shell, juce::Component& c, const juce::Component* root, std::vector<Found>& out)
{
    for (auto* child : c.getChildren())
    {
        if (auto* b = dynamic_cast<WsButton*>(child); b != nullptr && effectivelyVisible(b, &shell))
        {
            const auto font = b->theme().uiFont(b->density(), b->isSelected());
            const int need = juce::GlyphArrangement::getStringWidthInt(font, b->text()) + 2 * spacing::s;
            out.push_back({b, b->text(), b->text().isEmpty() || need <= b->getWidth(), visibleArea(shell, *b)});
        }
        else if (auto* icon = dynamic_cast<IconButton*>(child); icon != nullptr && effectivelyVisible(icon, &shell))
            out.push_back({icon, icon->text(), icon->contentFits(), visibleArea(shell, *icon)});
        collect(shell, *child, root, out);
    }
}

/// Auditoría automática: dos botones visibles no se solapan y el texto de cada botón cabe sin elipsis.
/// Devuelve los fallos como texto (vacío = limpio) y suma los botones auditados.
std::string audit(AppShell& shell, juce::Component& screen, int& audited)
{
    std::vector<Found> all;
    collect(shell, screen, &screen, all);
    std::string problems;
    for (std::size_t i = 0; i < all.size(); ++i)
    {
        const auto& a = all[i];
        ++audited;
        if (a.area.isEmpty())
            continue;
        if (a.text.isNotEmpty() && !a.textFits)
            problems +=
                "texto cortado '" + a.text.toStdString() + "' (ancho " + std::to_string(a.button->getWidth()) + ")\n";
        for (std::size_t j = i + 1; j < all.size(); ++j)
        {
            const auto inter = a.area.getIntersection(all[j].area);
            if (!inter.isEmpty() && inter.getWidth() > 1 && inter.getHeight() > 1)
                problems += "solape '" + a.text.toStdString() + "' con '" + all[j].text.toStdString() + "'\n";
        }
    }
    return problems;
}

struct Screen
{
    const char* name;
    const char* action; // acción del Rack ("" = Ajustes)
    SettingsSection section = SettingsSection::Midi;
};

constexpr Screen kScreens[] = {
    {"rack", "view:rack"},
    {"cadena", "view:chain"},
    {"io", "view:io"},
    {"snapshots", "view:snapshots"},
    {"biblioteca", "view:plugins"},
    {"ajustes-midi", "", SettingsSection::Midi},
    {"ajustes-tablet", "", SettingsSection::Tablet},
    {"ajustes-apariencia", "", SettingsSection::Appearance},
    {"ajustes-plugins", "", SettingsSection::Plugins},
    {"ajustes-datos", "", SettingsSection::Data},
};

constexpr TextScale kScales[] = {TextScale::Normal, TextScale::Large, TextScale::XLarge};
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws085 widgets: Settings > Appearance offers three text sizes and the current one is selected",
                 "[ws085][widgets]")
{
    ScaleGuard guard;
    Rig rig(Density::Normal, TextScale::Large, 1280, 760);
    rig.shell.openSettings(SettingsSection::Appearance);
    rig.shell.refresh(rig.now);
    for (const auto s : kScales)
    {
        REQUIRE(rig.shell.settings().textScaleButton(s) != nullptr);
        CHECK(rig.shell.settings().textScaleButton(s)->text().toStdString() == textScaleLabel(s));
        CHECK(rig.shell.settings().textScaleButton(s)->isSelected() == (s == TextScale::Large));
        CHECK(rig.shell.settings().textScaleButton(s)->getHeight() >= minTouchTarget(Density::Normal));
    }
    CHECK(rig.shell.appearance().textScale == TextScale::Large);
    CHECK(currentTextScale() == TextScale::Large);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws085 widgets: choosing a text size applies at once, notifies and does not touch the density",
                 "[ws085][widgets]")
{
    ScaleGuard guard;
    Rig rig(Density::Touch, TextScale::Normal, 1180, 720);
    rig.shell.openSettings(SettingsSection::Appearance);
    rig.shell.refresh(rig.now);
    const int fontBefore = metricsFor(Density::Touch).fontHeight;
    const auto fontPixels = rig.shell.settings().theme().uiFont(Density::Touch).getHeight();

    rig.shell.settings().textScaleButton(TextScale::XLarge)->onClick();
    rig.now += 100;
    rig.shell.refresh(rig.now);

    REQUIRE_FALSE(rig.chosen.empty());
    CHECK(rig.chosen.back() == Appearance{Density::Touch, ThemeMode::Dark, TextScale::XLarge});
    CHECK(rig.shell.appearance().density == Density::Touch);
    CHECK(currentTextScale() == TextScale::XLarge);
    CHECK(metricsFor(Density::Touch).fontHeight > fontBefore);
    CHECK(metricsFor(Density::Touch).controlHeight == 56);
    CHECK(rig.shell.settings().theme().uiFont(Density::Touch).getHeight() > fontPixels);
    // La pantalla se reconstruyó con la selección nueva, en la misma sección.
    CHECK(rig.shell.settings().section() == SettingsSection::Appearance);
    CHECK(rig.shell.settings().textScaleButton(TextScale::XLarge)->isSelected());
    CHECK_FALSE(rig.shell.settings().textScaleButton(TextScale::Normal)->isSelected());

    // Y se puede volver atrás.
    rig.shell.settings().textScaleButton(TextScale::Normal)->onClick();
    CHECK(rig.chosen.back().textScale == TextScale::Normal);
    CHECK(metricsFor(Density::Touch).fontHeight == fontBefore);
}

TEST_CASE_METHOD(JuceFixture, "ws085 widgets: density and theme changes keep the chosen text size", "[ws085][widgets]")
{
    ScaleGuard guard;
    Rig rig(Density::Normal, TextScale::Large, 1280, 760);
    rig.shell.openSettings(SettingsSection::Appearance);
    rig.shell.refresh(rig.now);
    rig.shell.settings().densityButton(Density::Touch)->onClick();
    CHECK(rig.chosen.back() == Appearance{Density::Touch, ThemeMode::Dark, TextScale::Large});
    rig.shell.settings().themeButton(ThemeMode::Light)->onClick();
    CHECK(rig.chosen.back() == Appearance{Density::Touch, ThemeMode::Light, TextScale::Large});
    CHECK(currentTextScale() == TextScale::Large);
}

TEST_CASE_METHOD(JuceFixture, "ws085 widgets: --text-scale= parses and is flagged as coming from the command line",
                 "[ws085][widgets]")
{
    const auto plain = appRootOptionsFromCommandLine("--density=touch", "BacklineDSP Free", "0.1.0");
    CHECK_FALSE(plain.textScaleFromCommandLine);
    CHECK(plain.textScale == TextScale::Normal);

    const auto named = appRootOptionsFromCommandLine("--text-scale=xlarge --theme=light", "BacklineDSP Free", "0.1.0");
    CHECK(named.textScaleFromCommandLine);
    CHECK(named.textScale == TextScale::XLarge);

    const auto factor = appRootOptionsFromCommandLine("--text-scale=1.15", "BacklineDSP Free", "0.1.0");
    CHECK(factor.textScaleFromCommandLine);
    CHECK(factor.textScale == TextScale::Large);

    const auto bad = appRootOptionsFromCommandLine("--text-scale=enorme", "BacklineDSP Free", "0.1.0");
    CHECK_FALSE(bad.textScaleFromCommandLine);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws085 audit: no overlaps or clipped button texts at the minimum window, Normal and Touch x 3 scales",
                 "[ws085][widgets][audit]")
{
    ScaleGuard guard;
    int audited = 0;
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const auto minimum = minimumWindowSize(density);
        for (const auto scale : kScales)
        {
            Rig rig(density, scale, minimum.width, minimum.height);
            rig.mock->learnSnapshot(rig.mock->state().snapshots[0].id); // una fila "esperando" también se audita
            for (const auto& screen : kScreens)
            {
                INFO("densidad " << densityName(density) << " escala " << textScaleName(scale) << " pantalla "
                                 << screen.name);
                if (std::string(screen.action).empty())
                {
                    rig.shell.openSettings(screen.section);
                }
                else
                {
                    rig.shell.closeSettings();
                    CHECK(rig.shell.rack().runAction(screen.action) == "ok");
                }
                rig.now += 100;
                rig.shell.refresh(rig.now);
                int count = 0;
                auto& root = std::string(screen.action).empty() ? static_cast<juce::Component&>(rig.shell.settings())
                                                                : static_cast<juce::Component&>(rig.shell.rack());
                const auto problems = audit(rig.shell, root, count);
                audited += count;
                CHECK(count > 0);
                INFO(problems);
                CHECK(problems.empty());
            }
        }
    }
    CHECK(audited > 500);
}

TEST_CASE_METHOD(JuceFixture, "ws085 audit: Settings buttons keep the touch target at every scale",
                 "[ws085][widgets][touch]")
{
    ScaleGuard guard;
    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto scale : kScales)
        {
            const auto minimum = minimumWindowSize(density);
            Rig rig(density, scale, minimum.width, minimum.height);
            rig.shell.openSettings();
            for (const auto section : {SettingsSection::Midi, SettingsSection::Tablet, SettingsSection::Appearance,
                                       SettingsSection::Plugins, SettingsSection::Data})
            {
                rig.shell.settings().setSection(section);
                rig.shell.refresh(rig.now);
                for (auto* b : rig.shell.settings().allButtons())
                {
                    INFO(densityName(density) << " " << textScaleName(scale) << " boton " << b->text().toStdString());
                    CHECK(b->getHeight() >= minTouchTarget(density));
                    CHECK(b->getWidth() >= minTouchTarget(density));
                }
            }
        }
}
