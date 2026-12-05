// WS-180 (e): el resto de vistas con el lenguaje «Consola», con widgets JUCE sin ventana (imagen de software y
// MockEngine). Sin escritorio real, sin dispositivos, sin entrada simulada. Nombres de TEST_CASE sólo ASCII.
//
// - La LookAndFeel de la ventana cubre Ajustes, las capas de la shell y los `Viewport` anidados, en cada tema.
// - Ajustes en Táctil: ningún botón queda bajo la barra de desplazamiento (a 1024 px tapaba «Táctil» y «Consola»).
// - Las filas de Cues y de Canales llevan el número en un bloque inverso con el color del dato; las cabeceras de tabla
// se
//   pasan a mayúsculas también con acentos («Envíos» -> «ENVÍOS»).
// - El selector de tema de Ajustes rotula el tema antiguo «Consola (v2)».

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/BacklineDSPLookAndFeel.h"
#include "backlinedsp/ui/ChannelsView.h"
#include "backlinedsp/ui/ConfirmButton.h"
#include "backlinedsp/ui/ConsoleStyle.h"
#include "backlinedsp/ui/SnapshotsView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <functional>
#include <vector>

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
    REQUIRE(MockEngine::loadFile(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline",
                                 MockScenario::Demo, kReferenceLimits, engine, error));
    return engine;
}

AppShellOptions options(Density density, ThemeMode mode)
{
    AppShellOptions o;
    o.density = density;
    o.theme = mode;
    o.animate = false;
    o.autoRefresh = false;
    return o;
}

struct Rig
{
    std::unique_ptr<MockEngine> mock = makeMock();
    AppShell shell;
    juce::uint32 now = 1000;

    Rig(Density density, ThemeMode mode, int w, int h) : shell(*mock, options(density, mode))
    {
        shell.setSize(w, h);
        shell.refresh(now);
    }
};

juce::Viewport* viewportOf(juce::Component& parent)
{
    for (auto* child : parent.getChildren())
        if (auto* vp = dynamic_cast<juce::Viewport*>(child))
            return vp;
    return nullptr;
}

std::uint32_t argb(const juce::Image& image, int x, int y)
{
    return image.getPixelAt(x, y).getARGB();
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws180e laf: the window installs the BacklineDSP look and feel in every theme",
                 "[ws180][ws180e][laf]")
{
    for (const auto mode : kAllThemes)
    {
        Rig rig(Density::Normal, mode, 1280, 760);
        INFO(themeName(mode));
        auto* laf = dynamic_cast<BacklineDSPLookAndFeel*>(&rig.shell.getLookAndFeel());
        REQUIRE(laf != nullptr);
        CHECK(laf->theme().mode() == mode);

        // Un Viewport anidado dentro de un componente cualquiera (ni WsComponent ni DesignComponent): antes heredaba la
        // LookAndFeel de JUCE y su barra salía en #42A2C8.
        juce::Component holder;
        juce::Viewport probe;
        holder.addAndMakeVisible(probe);
        rig.shell.addChildComponent(holder);
        const auto thumb = probe.getVerticalScrollBar().findColour(juce::ScrollBar::thumbColourId);
        CHECK(thumb == Theme(mode).outline());
        CHECK(thumb != juce::Colour(juce::uint32{0xFF42A2C8}));
        // Menús y campos de texto de las capas: también pasan por la misma LookAndFeel.
        CHECK(probe.findColour(juce::TextEditor::backgroundColourId) ==
              juce::Colour(juce::uint32{tokensFor(mode).surface3}));
        rig.shell.removeChildComponent(&holder);
    }
}

namespace
{
/// Componente anidado que cuenta cuántas veces se le avisa de un cambio de LookAndFeel.
struct LafProbe : juce::Component
{
    int changes = 0;
    void lookAndFeelChanged() override
    {
        ++changes;
    }
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws180e laf: a theme change from Settings reaches nested components",
                 "[ws180][ws180e][laf]")
{
    Rig rig(Density::Normal, ThemeMode::Dark, 1280, 760);
    rig.shell.openSettings(SettingsSection::Appearance);
    REQUIRE(rig.shell.settingsVisible());
    juce::Component holder;
    juce::Viewport probe;
    holder.addAndMakeVisible(probe);
    rig.shell.addChildComponent(holder);
    REQUIRE(rig.shell.settings().themeButton(ThemeMode::Light) != nullptr);
    LafProbe
        notified; // M3: un cambio de tema avisa a TODOS los hijos (`sendLookAndFeelChange`), no sólo a los repintados
    holder.addAndMakeVisible(notified);
    const int before = notified.changes;
    rig.shell.settings().themeButton(ThemeMode::Light)->onClick();
    CHECK(notified.changes > before);
    CHECK(probe.getVerticalScrollBar().findColour(juce::ScrollBar::thumbColourId) == Theme(ThemeMode::Light).outline());
    rig.shell.settings().themeButton(ThemeMode::Dark)->onClick();
    CHECK(probe.getVerticalScrollBar().findColour(juce::ScrollBar::thumbColourId) == Theme(ThemeMode::Dark).outline());
    rig.shell.removeChildComponent(&holder);
}

TEST_CASE_METHOD(JuceFixture, "ws180e settings: no button hides under the scroll bar (Touch at 1024 px)",
                 "[ws180][ws180e][settings]")
{
    struct Case
    {
        Density density;
        int w, h;
    };
    for (const auto c : {Case{Density::Touch, 1024, 768}, Case{Density::Touch, 1366, 768},
                         Case{Density::Normal, 1024, 768}, Case{Density::Compact, 1024, 768}})
    {
        Rig rig(c.density, ThemeMode::Dark, c.w, c.h);
        INFO("density " << static_cast<int>(c.density) << " " << c.w << "x" << c.h);
        rig.shell.openSettings(SettingsSection::Appearance);
        REQUIRE(rig.shell.settingsVisible());
        auto& settings = rig.shell.settings();
        auto* vp = viewportOf(settings);
        REQUIRE(vp != nullptr);
        const int visible = vp->getMaximumVisibleWidth();
        int widest = 0;
        for (auto* b : settings.allButtons())
        {
            if (b->getParentComponent() != vp->getViewedComponent())
                continue;
            widest = std::max(widest, b->getRight());
            CHECK(b->getRight() <= visible);
        }
        CHECK(widest > 0);
        CHECK(vp->getViewedComponent()->getWidth() <= visible);
        // El selector de tema es la tercera columna: sus botones «Táctil» (densidad) y los de tema caben enteros.
        for (const auto mode : kAllThemes)
        {
            auto* b = settings.themeButton(mode);
            REQUIRE(b != nullptr);
            CHECK(b->getRight() <= visible);
        }
        REQUIRE(settings.densityButton(Density::Touch) != nullptr);
        CHECK(settings.densityButton(Density::Touch)->getRight() <= visible);
        // El alto táctil no se toca.
        for (auto* b : settings.allButtons())
            if (b->getParentComponent() == vp->getViewedComponent() && b->isVisible())
                CHECK(b->getHeight() >= controlHeight(c.density));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws180e settings: the theme selector says Consola (v2) for the old theme",
                 "[ws180][ws180e][settings]")
{
    Rig rig(Density::Normal, ThemeMode::Dark, 1280, 760);
    rig.shell.openSettings(SettingsSection::Appearance);
    auto& settings = rig.shell.settings();
    REQUIRE(settings.themeButton(ThemeMode::Consola) != nullptr);
    CHECK(settings.themeButton(ThemeMode::Consola)->text() == "Consola (v2)");
    CHECK(settings.themeButton(ThemeMode::Dark)->text() == juce::String::fromUTF8("Cl\xc3\xa1sico oscuro"));
    CHECK(settings.themeButton(ThemeMode::Light)->text() == juce::String::fromUTF8("Cl\xc3\xa1sico claro"));
    CHECK(settings.themeButton(ThemeMode::Estudio)->text() == "Estudio");
    // Elegirlo sigue guardando la misma clave interna.
    std::vector<Appearance> chosen;
    rig.shell.onAppearanceChanged = [&](Appearance a) { chosen.push_back(a); };
    settings.themeButton(ThemeMode::Consola)->onClick();
    REQUIRE_FALSE(chosen.empty());
    CHECK(chosen.back().theme == ThemeMode::Consola);
    CHECK(std::string(themeName(chosen.back().theme)) == "consola");
}

TEST_CASE("ws180e headers: uppercase keeps accents and the n with tilde", "[ws180][ws180e][type]")
{
    CHECK(console::headerText(juce::String::fromUTF8("Env\xc3\xados")) == juce::String::fromUTF8("ENV\xc3\x8dOS"));
    CHECK(console::headerText(juce::String::fromUTF8("Acci\xc3\xb3n")) == juce::String::fromUTF8("ACCI\xc3\x93N"));
    CHECK(console::headerText(juce::String::fromUTF8("Tama\xc3\xb1o del texto")) ==
          juce::String::fromUTF8("TAMA\xc3\x91O DEL TEXTO"));
    CHECK(console::headerText(juce::String::fromUTF8("Diagn\xc3\xb3stico")) ==
          juce::String::fromUTF8("DIAGN\xc3\x93STICO"));
    CHECK(console::headerText("Cues (3)") == "CUES (3)");
    CHECK(console::headerText(juce::String()).isEmpty());
}

TEST_CASE_METHOD(JuceFixture, "ws180e rows: a cue row and a channel row carry the number in an inverse block",
                 "[ws180][ws180e][rows]")
{
    for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
        for (const auto density : {Density::Normal, Density::Touch})
        {
            INFO(themeName(mode) << " " << static_cast<int>(density));
            const auto tk = tokensFor(mode);
            const auto m = metricsFor(density);
            const int blockW = m.controlHeight;
            const Theme theme(mode);

            // --- Cues
            for (const std::uint32_t colour : {std::uint32_t{0xFFE5534B}, std::uint32_t{0}})
            {
                SnapshotRow row;
                row.setStyle(theme, density);
                row.setSize(320, SnapshotRow::preferredHeight(density));
                SnapshotView view;
                view.name = "Cancion";
                view.colourArgb = colour;
                row.setData(3, view, false, false);
                const auto image = row.createComponentSnapshot(row.getLocalBounds(), true, 1.0f);
                const std::uint32_t expectBlock = colour != 0 ? colour : tk.fg;
                CHECK(argb(image, 4, 6) == expectBlock);
                CHECK(argb(image, blockW - 3, row.getHeight() - 7) == expectBlock);
                // Fuera del bloque, la superficie de la fila.
                CHECK(argb(image, blockW + 6, 6) == theme.surface().getARGB());
            }

            // --- Canales
            for (const std::uint32_t colour : {std::uint32_t{0xFF4FD18B}, std::uint32_t{0}})
            {
                ChannelsRowView row;
                row.setStyle(theme, density);
                row.setSize(320, ChannelsRowView::preferredHeight(density));
                ChannelsRow data;
                data.number = 2;
                data.name = "Voz";
                data.colourArgb = colour;
                data.patchText = "Ent 2 · Sal 2";
                row.setRow(data, false);
                const auto image = row.createComponentSnapshot(row.getLocalBounds(), true, 1.0f);
                const std::uint32_t expectBlock = colour != 0 ? colour : tk.fg;
                CHECK(argb(image, 4, 6) == expectBlock);
                CHECK(argb(image, blockW + 6, 8) == theme.surface().getARGB());
            }
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws180e confirm: the latched PANIC border keeps 3 px in the classics, also while the long press runs",
                 "[ws180][ws180e][confirm]")
{
    const auto ring = [](const juce::Image& image, int y)
    {
        const auto first = argb(image, 0, y);
        int n = 0;
        while (n < 8 && argb(image, n, y) == first)
            ++n;
        return n;
    };
    for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
        for (const auto density : {Density::Normal, Density::Touch})
        {
            INFO(themeName(mode) << " " << static_cast<int>(density));
            const auto tk = tokensFor(mode);
            const int h = metricsFor(density).controlHeight;
            const auto make = [&](bool latched)
            {
                auto b = std::make_unique<ConfirmButton>(juce::String::fromUTF8("P\xc3\x81NICO\nactivo"), false);
                b->setLook(ConfirmButton::Look::Panic);
                b->setDesignStyle(mode, density, TextScale::Normal);
                b->setSize(190, h);
                b->setLatched(latched);
                return b;
            };
            // Activo (enganchado): 3 px como antes de WS-180 (e) (`emphasisBorderStrong`), no 2. (Apagado, borde y
            // relleno son el mismo rojo: el borde fino no se distingue.)
            auto on = make(true);
            CHECK(Theme(mode).emphasisBorderStrong() == 3.0f);
            const auto onImage = on->createComponentSnapshot(on->getLocalBounds(), true, 1.0f);
            CHECK(ring(onImage, h / 2) == 3);
            CHECK(argb(onImage, 0, h / 2) == tk.dangerFill);
            // «Armado» para apagar: este botón no tiene doble toque, se apaga manteniendo 1 s; con la pulsación a mitad
            // el borde sigue siendo el de 3 px y la barra de progreso cubre media cara.
            auto holding = make(true);
            holding->pressAt(static_cast<std::int64_t>(juce::Time::getMillisecondCounter()) - 500);
            const auto holdImage = holding->createComponentSnapshot(holding->getLocalBounds(), true, 1.0f);
            CHECK(ring(holdImage, h / 2) == 3);
            CHECK(argb(holdImage, 0, h / 2) == tk.dangerFill);
            CHECK(argb(holdImage, 20, h / 2) != argb(onImage, 20, h / 2)); // la barra de progreso se ve
        }
}

TEST_CASE_METHOD(JuceFixture, "ws180e rows: the selected row uses the emphasis border and the amber selection",
                 "[ws180][ws180e][rows]")
{
    for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
    {
        const Theme theme(mode);
        SnapshotRow row;
        row.setStyle(theme, Density::Normal);
        row.setSize(320, SnapshotRow::preferredHeight(Density::Normal));
        SnapshotView view;
        view.name = "Cancion";
        view.colourArgb = 0xFFE5534B;
        row.setData(1, view, true, true);
        const auto image = row.createComponentSnapshot(row.getLocalBounds(), true, 1.0f);
        // El borde de lo elegido es el ámbar de la selección, en el centro del lado derecho (sin radios que lo corten).
        const int y = row.getHeight() / 2;
        // El trazo (2 px, centrado en el borde de la fila a 1 px del lado) ocupa las columnas 318 y 319.
        CHECK(argb(image, 319, y) == theme.selection().getARGB());
        CHECK(argb(image, 318, y) == theme.selection().getARGB());
        CHECK(argb(image, 316, y) != theme.selection().getARGB());
    }
}
