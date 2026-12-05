// WS-072: componentes del sistema de diseño v2 (ADR-0010) y galería. Sin ventanas en el escritorio (los componentes se
// construyen y pintan fuera de pantalla), sin dispositivos reales y sin entrada simulada del sistema: los gestos se
// prueban llamando a los manejadores de teclado y a las devoluciones de llamada. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/BigFader.h"
#include "backlinedsp/ui/BigMeter.h"
#include "backlinedsp/ui/BudgetBarView.h"
#include "backlinedsp/ui/DesignGallery.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/Gallery.h"
#include "backlinedsp/ui/IconButton.h"
#include "backlinedsp/ui/MiniPanel.h"
#include "backlinedsp/ui/MoreCard.h"
#include "backlinedsp/ui/PluginCard.h"
#include "backlinedsp/ui/StateChip.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <string>

using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

constexpr Density kDensities[] = {Density::Compact, Density::Normal, Density::Touch};
constexpr TextScale kScales[] = {TextScale::Normal, TextScale::Large, TextScale::XLarge};
constexpr ThemeMode kThemes[] = {ThemeMode::Dark, ThemeMode::Light};

struct TempDir
{
    std::filesystem::path path;
    TempDir()
    {
        std::random_device rd;
        path = std::filesystem::temp_directory_path() / ("ws072-" + std::to_string(rd()));
        std::filesystem::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

int distinctColours(const juce::Image& image)
{
    std::set<juce::uint32> seen;
    for (int y = 0; y < image.getHeight(); y += 2)
        for (int x = 0; x < image.getWidth(); x += 2)
            seen.insert(image.getPixelAt(x, y).getARGB());
    return static_cast<int>(seen.size());
}

PluginCardModel cardModel(CardState state = CardState::Active)
{
    PluginCardModel m;
    m.name = "EQ voz";
    m.format = "CLAP";
    m.vendor = "Eclipse";
    m.latencyMs = 0.4;
    m.state = state;
    m.family = PluginFamily::EqFilter;
    m.activityDb = -18.0f;
    return m;
}

bool isAncestor(const juce::Component* maybeAncestor, const juce::Component* c)
{
    for (auto* p = c->getParentComponent(); p != nullptr; p = p->getParentComponent())
        if (p == maybeAncestor)
            return true;
    return false;
}
} // namespace

// --- Fuentes ---

TEST_CASE_METHOD(JuceFixture, "ws072 fonts: embedded Plex registers and its digits are tabular", "[ws072][fonts]")
{
    FontRegistry reg;
    CHECK_FALSE(reg.embedded());
    REQUIRE(reg.loadEmbedded());
    CHECK(reg.embedded());
    CHECK(reg.source() == FontRegistry::Source::Embedded);

    const auto sans = reg.font(TypeRole::Body, Density::Normal, TextScale::Normal);
    const auto mono = reg.font(TypeRole::ValueSmall, Density::Normal, TextScale::Normal);
    CHECK(sans.getTypefaceName().containsIgnoreCase("plex"));
    CHECK(mono.getTypefaceName().containsIgnoreCase("plex"));
    CHECK(sans.getTypefaceName() != mono.getTypefaceName());
    // Las cifras de Plex miden 600/1000 de em: 14 px de em dan 8,4 px; Mono a 13 px da 7,8 px.
    const auto w = [](const juce::Font& f, const char* s) { return juce::GlyphArrangement::getStringWidth(f, s); };
    for (const char* digit : {"0", "1", "7", "8"})
    {
        CHECK(std::abs(w(sans, digit) - 8.4f) < 0.35f);
        CHECK(std::abs(w(mono, digit) - 7.8f) < 0.35f);
    }
    // El tamaño es de em: 18 px de em dan cifras de 10,8 px, y crece con la escala del texto.
    const auto big = reg.font(TypeRole::Title, Density::Normal, TextScale::Normal);
    CHECK(std::abs(w(big, "0") - 10.8f) < 0.4f);
    const auto scaled = reg.font(TypeRole::Body, Density::Normal, TextScale::XLarge);
    CHECK(std::abs(w(scaled, "0") - 10.8f) < 0.4f); // 14 x 1,3 = 18
}

TEST_CASE_METHOD(JuceFixture, "ws072 fonts: loading from a folder works and a missing folder falls back to the system",
                 "[ws072][fonts]")
{
    TempDir empty;
    FontRegistry reg;
    CHECK_FALSE(reg.loadFrom(empty.path));
    CHECK_FALSE(reg.embedded());
    CHECK(reg.source() == FontRegistry::Source::System);
    // Con la reserva del sistema la UI sigue funcionando: la fuente existe, mide y pinta.
    const auto fallback = reg.font(TypeRole::Body, Density::Normal, TextScale::Normal);
    CHECK(fallback.getHeight() > 0.0f);
    CHECK(juce::GlyphArrangement::getStringWidth(fallback, "BacklineDSP") > 10.0f);
    CHECK(reg.font(TypeRole::ValueSmall, Density::Touch, TextScale::XLarge).getHeight() > 0.0f);

    // Archivos corruptos: tampoco rompen.
    for (const char* file :
         {FontRegistry::sansRegularFile, FontRegistry::sansSemiBoldFile, FontRegistry::monoSemiBoldFile})
        std::ofstream(empty.path / file, std::ios::binary) << "no soy una fuente";
    CHECK_FALSE(reg.loadFrom(empty.path));
    CHECK_FALSE(reg.embedded());

    // Los archivos reales de resources/fonts sí.
    REQUIRE(reg.loadFrom(std::filesystem::path(BACKLINEDSP_UI_FONTS_DIR)));
    CHECK(reg.source() == FontRegistry::Source::Directory);
    CHECK(reg.font(TypeRole::Body, Density::Normal, TextScale::Normal).getTypefaceName().containsIgnoreCase("plex"));
}

// --- Iconos ---

TEST_CASE_METHOD(JuceFixture, "ws072 icons: every icon parses, is not empty and fits its 24 px grid", "[ws072][icons]")
{
    for (int i = 0; i < kIconCount; ++i)
    {
        const auto icon = static_cast<Icon>(i);
        const auto& path = iconPath(icon);
        INFO(iconSpec(icon).name);
        CHECK_FALSE(path.isEmpty());
        const auto b = path.getBounds();
        // WS-142: todo icono tiene trazado no vacío con al menos una dimensión > 0 y la otra >= 0; los que no son
        // rectas miden al menos 2 px en las dos. Excepción explícita: «minus» es una recta horizontal.
        CHECK(std::max(b.getWidth(), b.getHeight()) > 0.0f);
        CHECK(std::min(b.getWidth(), b.getHeight()) >= 0.0f);
        if (iconSpec(icon).name == "minus")
        {
            CHECK(b.getWidth() >= 2.0f);
            CHECK(b.getHeight() == 0.0f);
        }
        else
        {
            CHECK(b.getWidth() >= 2.0f);
            CHECK(b.getHeight() >= 2.0f);
        }
        // La línea media cabe en la rejilla; el trazo de 1,75 px añade media anchura por cada lado.
        CHECK(b.getX() >= 0.5f);
        CHECK(b.getY() >= 0.5f);
        CHECK(b.getRight() <= kIconGrid - 0.5f);
        CHECK(b.getBottom() <= kIconGrid - 0.5f);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws072 icons: drawing paints pixels at 16, 20 and 24 px for all 47 icons",
                 "[ws072][icons]")
{
    for (const int side : {16, 20, 24})
        for (int i = 0; i < kIconCount; ++i)
        {
            juce::Image img(juce::Image::ARGB, side, side, true);
            {
                juce::Graphics g(img);
                drawIcon(g, static_cast<Icon>(i), img.getBounds().toFloat(), juce::Colours::white);
            }
            int painted = 0;
            for (int y = 0; y < side; ++y)
                for (int x = 0; x < side; ++x)
                    painted += img.getPixelAt(x, y).getAlpha() > 64 ? 1 : 0;
            INFO(iconSpec(static_cast<Icon>(i)).name << " a " << side << " px");
            CHECK(painted >= 6);
        }
}

// --- Botón de icono ---

TEST_CASE_METHOD(JuceFixture, "ws072 icon button: minimum touch target, toggling and disabled state", "[ws072][button]")
{
    for (const auto d : kDensities)
        for (const auto s : kScales)
        {
            IconButton b;
            b.setStyle(ThemeMode::Dark, d, s);
            const auto& m = b.metrics();
            CHECK(b.idealWidth() == m.ctl);
            CHECK(b.isInteractive());
            b.setText("Abrir todo");
            CHECK(b.idealWidth() > m.ctl);
            b.setSize(b.idealWidth(), m.ctl);
            CHECK(b.contentFits());
            b.setSize(m.ctl, m.ctl);
            CHECK_FALSE(b.contentFits()); // el texto no cabe en un cuadrado
        }
    CHECK(layoutFor(Density::Normal, TextScale::Normal).ctl >= 44);
    CHECK(layoutFor(Density::Touch, TextScale::Normal).ctl >= 56);

    IconButton b;
    b.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    b.setSize(44, 44);
    int clicks = 0;
    b.onClick = [&] { ++clicks; };
    b.setToggleable(true);
    CHECK(b.keyPressed(juce::KeyPress(juce::KeyPress::returnKey)));
    CHECK(clicks == 1);
    CHECK(b.isToggled());
    CHECK(b.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)));
    CHECK_FALSE(b.isToggled());
    b.setEnabled(false);
    b.keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
    CHECK(clicks == 2); // desactivado no dispara
    CHECK_FALSE(b.keyPressed(juce::KeyPress('x')));
}

// --- Etiqueta de estado y barra de presupuesto ---

TEST_CASE_METHOD(JuceFixture, "ws072 chip: every kind has its own icon and text colour, never colour alone",
                 "[ws072][chip]")
{
    StateChip chip;
    chip.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    std::set<int> icons;
    std::set<std::uint32_t> colours;
    for (const auto k :
         {ChipKind::Neutral, ChipKind::Ok, ChipKind::Warn, ChipKind::Danger, ChipKind::Bypass, ChipKind::Lock})
    {
        icons.insert(static_cast<int>(StateChip::iconFor(k)));
        colours.insert(chip.textColourFor(k));
    }
    CHECK(icons.size() == 6);
    CHECK(colours.size() == 6);
    chip.setKind(ChipKind::Warn);
    chip.setText("Cerca del l\xc3\xadmite");
    chip.setSize(chip.idealWidth(), chip.chipHeight());
    CHECK(chip.contentFits());
    CHECK(chip.chipHeight() >= chip.metrics().cardGap + 16);
    chip.setSize(chip.idealWidth() - 10, chip.chipHeight());
    CHECK_FALSE(chip.contentFits());
}

TEST_CASE_METHOD(JuceFixture, "ws072 budget bar: levels, words and nothing without a budget", "[ws072][budget]")
{
    BudgetBarView bar;
    bar.setStyle(ThemeMode::Light, Density::Normal, TextScale::Normal);
    bar.setBudget(0.0f, 1.0);
    CHECK(bar.bar().level == BudgetLevel::None);
    CHECK(bar.preferredHeight() == 0);
    bar.setBudget(5.0f, 1.2);
    CHECK(bar.bar().level == BudgetLevel::Ok);
    CHECK(bar.bar().word == "dentro");
    bar.setBudget(5.0f, 4.2);
    CHECK(bar.bar().level == BudgetLevel::Warning);
    bar.setBudget(5.0f, 6.3);
    CHECK(bar.bar().level == BudgetLevel::Over);
    CHECK(bar.bar().word == "excede");
    CHECK(bar.preferredHeight() > 8);
    bar.setSize(bar.idealWidth(), bar.preferredHeight());
    CHECK(bar.contentFits());
    const auto image = bar.createComponentSnapshot(bar.getLocalBounds(), true, 1.0f);
    CHECK(distinctColours(image) > 3);
}

// --- Medidor y fader grandes ---

TEST_CASE_METHOD(JuceFixture, "ws072 big meter: well inside bounds, zones painted and clip lit", "[ws072][meter]")
{
    for (const auto d : kDensities)
    {
        BigMeter meter;
        meter.setStyle(ThemeMode::Light, d, TextScale::Normal);
        meter.setReadoutVisible(true);
        meter.setLabel("1");
        CHECK(meter.preferredWidth() >= meter.metrics().meterWidth);
        meter.setSize(meter.preferredWidth() + 10, 200);
        const auto well = meter.wellBounds();
        CHECK(meter.getLocalBounds().contains(well));
        CHECK(well.getWidth() == meter.metrics().meterWidth);
        CHECK(meter.contentFits());

        meter.setLevels({-6.0f, -6.0f});
        meter.setHoldDb(-3.0f);
        auto image = meter.createComponentSnapshot(meter.getLocalBounds(), true, 1.0f);
        const auto dark = darkTokens();
        // Abajo del pozo la barra es verde (tono oscuro de `ok`, también con el tema claro).
        const auto bottom = image.getPixelAt(well.getCentreX(), well.getBottom() - 4);
        CHECK(bottom.getARGB() == static_cast<juce::uint32>(dark.ok));
        // El pozo tiene el color de `meterTrack` en los dos temas, arriba, sin señal.
        const auto top = image.getPixelAt(well.getCentreX(), well.getY() + 12);
        CHECK(top.getARGB() == static_cast<juce::uint32>(darkTokens().meterTrack));
        // Clip: el indicador de arriba pasa a `danger`.
        meter.setClip(true);
        image = meter.createComponentSnapshot(meter.getLocalBounds(), true, 1.0f);
        CHECK(image.getPixelAt(well.getCentreX(), well.getY() + 4).getARGB() == static_cast<juce::uint32>(dark.danger));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws072 big fader: keyboard, range, value text and grip width", "[ws072][fader]")
{
    for (const auto d : kDensities)
    {
        BigFader f;
        f.setStyle(ThemeMode::Dark, d, TextScale::Normal);
        CHECK(f.minWidth() >= 44);
        CHECK(f.minWidth() >= f.metrics().ctl);
        CHECK(f.isInteractive());
        f.setSize(f.minWidth() + 28, f.preferredHeight() + 2 * f.metrics().ctl);
        const auto track = f.trackBounds();
        CHECK(track.getY() > static_cast<float>(f.metrics().valueLine)); // el valor queda encima del carril
        CHECK(track.getBottom() <= static_cast<float>(f.getHeight()));
    }
    BigFader f;
    f.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    f.setSize(80, 300);
    std::vector<float> seen;
    f.onValueChanged = [&](float v) { seen.push_back(v); };
    CHECK(f.valueText() == juce::String::fromUTF8("+0,0 dB"));
    CHECK(f.keyPressed(juce::KeyPress(juce::KeyPress::downKey)));
    CHECK(f.valueDb() == -1.0f);
    CHECK(f.valueText() == juce::String::fromUTF8("\xe2\x88\x92"
                                                  "1,0 dB"));
    CHECK(f.keyPressed(juce::KeyPress(juce::KeyPress::upKey, juce::ModifierKeys::shiftModifier, 0)));
    CHECK(std::abs(f.valueDb() - (-0.9f)) < 1e-4f);
    for (int i = 0; i < 20; ++i)
        f.keyPressed(juce::KeyPress(juce::KeyPress::upKey));
    CHECK(f.valueDb() == 6.0f); // tope de la escala
    CHECK(f.keyPressed(juce::KeyPress(juce::KeyPress::homeKey)));
    CHECK(f.valueDb() == 0.0f);
    f.setValueDb(-200.0f);
    CHECK(f.valueDb() == -60.0f);
    CHECK(f.valueText() == juce::String::fromUTF8("\xe2\x88\x92\xe2\x88\x9e dB"));
    CHECK(seen.size() >= 10); // cada cambio real avisa una vez; el tope no repite
    CHECK_FALSE(f.keyPressed(juce::KeyPress('q')));
}

// --- Parámetros y mini-panel ---

TEST_CASE_METHOD(JuceFixture, "ws072 param bar: keys, toggles, choices and unavailable parameters", "[ws072][param]")
{
    ParamBar bar;
    bar.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    bar.setSize(150, bar.metrics().ctl);
    ParamModel p;
    p.name = "Umbral";
    p.valueText = "\xe2\x88\x92"
                  "18,0 dB";
    p.norm = 0.5f;
    bar.setParam(p);
    std::vector<float> seen;
    bar.onNormChanged = [&](float n) { seen.push_back(n); };
    CHECK(bar.keyPressed(juce::KeyPress(juce::KeyPress::rightKey)));
    CHECK(std::abs(seen.back() - 0.51f) < 1e-5f);
    CHECK(bar.keyPressed(juce::KeyPress(juce::KeyPress::leftKey, juce::ModifierKeys::shiftModifier, 0)));
    CHECK(std::abs(seen.back() - 0.509f) < 1e-5f);

    p.kind = ParamKind::Toggle;
    p.norm = 1.0f;
    bar.setParam(p);
    CHECK(bar.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)));
    CHECK(seen.back() == 0.0f);
    CHECK(bar.keyPressed(juce::KeyPress(juce::KeyPress::returnKey)));
    CHECK(seen.back() == 1.0f);

    p.kind = ParamKind::Choice;
    p.choiceCount = 3;
    p.norm = 0.0f;
    bar.setParam(p);
    bar.keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
    CHECK(std::abs(seen.back() - 0.5f) < 1e-5f);
    bar.keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
    CHECK(seen.back() == 1.0f);
    bar.keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
    CHECK(seen.back() == 0.0f); // da la vuelta

    const auto count = seen.size();
    p.kind = ParamKind::Continuous;
    p.available = false;
    bar.setParam(p);
    CHECK_FALSE(bar.isEnabled());
    CHECK_FALSE(bar.keyPressed(juce::KeyPress(juce::KeyPress::rightKey)));
    CHECK(seen.size() == count);
}

TEST_CASE_METHOD(JuceFixture, "ws072 mini panel: columns, height, 2 to 8 parameters and no overlaps",
                 "[ws072][minipanel]")
{
    for (const auto d : kDensities)
        for (const auto s : kScales)
        {
            const auto m = layoutFor(d, s);
            const int wide = 2 * m.paramMin + m.gap + 2 * m.stripPad;
            CHECK(MiniPanel::columnsFor(wide, m) == 2);
            CHECK(MiniPanel::columnsFor(wide - 1, m) == 1);
            CHECK(MiniPanel::columnsFor(m.stripMinWidth - 2 * m.stripPad, m) <= 2);
            // 4 parametros en 2 columnas = 2 filas + acciones; en 1 columna = 4 filas + acciones.
            CHECK(MiniPanel::heightFor(4, 2, m) == 1 + m.stripPad + 3 * m.ctl + 2 * m.cardGap + m.stripPad);
            CHECK(MiniPanel::heightFor(4, 1, m) == 1 + m.stripPad + 5 * m.ctl + 4 * m.cardGap + m.stripPad);
            CHECK(MiniPanel::heightFor(1, 1, m) == MiniPanel::heightFor(2, 1, m));  // acotado a 2
            CHECK(MiniPanel::heightFor(20, 2, m) == MiniPanel::heightFor(8, 2, m)); // y a 8
        }

    MiniPanel panel;
    panel.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    std::vector<ParamModel> params(12);
    for (std::size_t i = 0; i < params.size(); ++i)
    {
        params[i].name = "P" + std::to_string(i);
        params[i].valueText = "50 %";
        params[i].norm = 0.5f;
    }
    panel.setParams(params);
    CHECK(panel.paramCount() == MiniPanel::maxParams);
    const auto& m = panel.metrics();
    const int width = 2 * m.paramMin + m.gap + 2 * m.stripPad + 8;
    panel.setSize(width, MiniPanel::heightFor(8, 2, m));
    std::vector<juce::Rectangle<int>> boxes;
    for (int i = 0; i < panel.paramCount(); ++i)
    {
        const auto b = panel.bar(i).getBounds();
        CHECK(b.getHeight() == m.ctl);
        CHECK(b.getWidth() >= m.paramMin);
        boxes.push_back(b);
    }
    boxes.push_back(panel.openAllButton().getBounds());
    boxes.push_back(panel.moreButton().getBounds());
    for (std::size_t i = 0; i < boxes.size(); ++i)
    {
        CHECK(panel.getLocalBounds().contains(boxes[i]));
        for (std::size_t j = i + 1; j < boxes.size(); ++j)
            CHECK_FALSE(boxes[i].intersects(boxes[j]));
    }
    int changed = -1;
    panel.onParamChanged = [&](int index, float) { changed = index; };
    panel.bar(3).keyPressed(juce::KeyPress(juce::KeyPress::rightKey));
    CHECK(changed == 3);
    panel.setShowMoreButton(false);
    CHECK_FALSE(panel.moreButton().isVisible());
    int openAll = 0;
    panel.onOpenAll = [&] { ++openAll; };
    const_cast<IconButton&>(panel.openAllButton()).keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
    CHECK(openAll == 1);
}

// --- Tarjeta de plugin ---

TEST_CASE("ws072 card: status texts and the meta line drop vendor first and format second", "[ws072][card]")
{
    CHECK(cardStatusText(cardModel(CardState::Active)).empty());
    CHECK(cardStatusText(cardModel(CardState::Bypass)) == "En bypass");
    CHECK(cardStatusText(cardModel(CardState::Loading)) == "Cargando\xe2\x80\xa6 (en seco)");
    CHECK(cardStatusText(cardModel(CardState::Failed)) == "No se pudo cargar");
    CHECK(cardStatusText(cardModel(CardState::Sanitized)) == "Salida silenciada (NaN)");
    CHECK(cardStatusText(cardModel(CardState::Inactive)) == "L\xc3\xadmite de Free");
    auto failed = cardModel(CardState::Failed);
    failed.reason = "Falta el plugin";
    CHECK(cardStatusText(failed) == "Falta el plugin");

    auto m = cardModel();
    const auto parts = cardMetaParts(m);
    CHECK(joinMeta(parts, false, false) == "CLAP \xc2\xb7 0,4 ms \xc2\xb7 Eclipse");
    CHECK(joinMeta(parts, true, false) == "CLAP \xc2\xb7 0,4 ms");
    CHECK(joinMeta(parts, true, true) == "0,4 ms"); // la latencia se queda
    m.position = 3;
    CHECK(joinMeta(cardMetaParts(m), false, false) == "3 \xc2\xb7 CLAP \xc2\xb7 0,4 ms \xc2\xb7 Eclipse");
    m.latencyMs = -1.0;
    CHECK(joinMeta(cardMetaParts(m), true, true) == "3");
}

TEST_CASE_METHOD(JuceFixture, "ws072 card: heights, touch targets and a layout without overlaps", "[ws072][card]")
{
    for (const auto d : kDensities)
        for (const auto s : kScales)
            for (const auto form : {CardForm::Full, CardForm::Compact})
            {
                PluginCard card;
                card.setStyle(ThemeMode::Dark, d, s);
                card.setForm(form);
                card.setModel(cardModel());
                const auto& m = card.metrics();
                const int h = card.preferredHeight();
                CHECK(h == (form == CardForm::Full ? m.cardFull : m.cardCompact));
                CHECK(h >= m.ctl);
                for (const int width : {m.stripMinWidth - 2 * m.stripPad, 300, 420})
                {
                    card.setSize(width, h);
                    const auto l = card.layout();
                    CHECK(l.bypass.getWidth() >= m.ctl);
                    CHECK(l.bypass.getHeight() >= m.ctl);
                    CHECK(card.getLocalBounds().contains(l.name));
                    CHECK(card.getLocalBounds().contains(l.bypass));
                    CHECK_FALSE(l.name.intersects(l.bypass));
                    CHECK(l.text.getX() >= l.bypass.getRight());
                    CHECK(l.text.getRight() <= l.name.getRight());
                    if (l.eyeVisible)
                    {
                        // WS-180 (b): tres celdas; el ojo es un objetivo completo y el nombre no baja de su mínimo
                        CHECK(l.eye.getWidth() >= m.ctl);
                        CHECK(l.eye.getHeight() >= m.ctl);
                        CHECK_FALSE(l.eye.intersects(l.name));
                        CHECK_FALSE(l.eye.intersects(l.bypass));
                    }
                }
                // WS-180 (b): ya no hay botón «...» ni caja de identidad; con un ancho grande el nombre tiene sitio de
                // sobra
                card.setSize(420, h);
                CHECK(card.layout().text.getWidth() >= m.textMin);
                CHECK(card.getNumChildComponents() == 2); // la celda de bypass y la del ojo
            }
}

// WS-180 (b): sustituye a «the more button hides when the text would fall below textMin» (el botón «...» ya no existe).
TEST_CASE_METHOD(JuceFixture, "ws072 card: there is no more button at any width (the menu is the long press)",
                 "[ws072][card]")
{
    PluginCard card;
    card.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    card.setModel(cardModel());
    const auto& m = card.metrics();
    for (const int width : {188, 220, 300, 420})
    {
        card.setSize(width, m.cardFull);
        INFO("ancho " << width);
        CHECK(card.getNumChildComponents() == 2);
        CHECK(card.layout().text.getWidth() > 0);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws072 card: states, bypass button and gestures through callbacks", "[ws072][card]")
{
    PluginCard card;
    card.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    card.setSize(320, card.metrics().cardFull);
    std::vector<bool> bypass;
    int activated = 0, menu = 0, opened = 0;
    card.onBypass = [&](bool on) { bypass.push_back(on); };
    card.onActivate = [&] { ++activated; };
    card.onMenu = [&] { ++menu; };
    card.onOpenScreen = [&] { ++opened; };

    auto bypassButton = [&]() -> IconButton*
    {
        for (auto* c : card.getChildren())
            if (auto* b = dynamic_cast<IconButton*>(c); b != nullptr && b->getBounds() == card.layout().bypass)
                return b;
        return nullptr;
    };

    card.setModel(cardModel(CardState::Active));
    REQUIRE(bypassButton() != nullptr);
    CHECK(bypassButton()->isEnabled());
    CHECK_FALSE(bypassButton()->isToggled());
    bypassButton()->keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
    REQUIRE(bypass.size() == 1);
    CHECK(bypass.back()); // activo -> pide bypass

    card.setModel(cardModel(CardState::Bypass));
    CHECK(bypassButton()->isToggled());
    bypassButton()->keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
    CHECK_FALSE(bypass.back()); // en bypass -> pide quitarlo

    for (const auto st : {CardState::Loading, CardState::Failed, CardState::Inactive})
    {
        card.setModel(cardModel(st));
        CHECK_FALSE(bypassButton()->isEnabled()); // B desactivado
    }
    for (const auto st : {CardState::Active, CardState::Sanitized, CardState::Bypass})
    {
        card.setModel(cardModel(st));
        CHECK(bypassButton()->isEnabled());
    }

    CHECK(card.keyPressed(juce::KeyPress(juce::KeyPress::returnKey)));
    CHECK(activated == 1);
    CHECK(card.keyPressed(juce::KeyPress(juce::KeyPress::F10Key, juce::ModifierKeys::shiftModifier, 0)));
    CHECK(menu == 1);
    card.mouseDoubleClick(juce::MouseEvent(
        juce::Desktop::getInstance().getMainMouseSource(), {5.0f, 5.0f}, juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, &card, &card, juce::Time::getCurrentTime(), {5.0f, 5.0f}, juce::Time::getCurrentTime(), 2, false));
    CHECK(opened == 1);
    CHECK_FALSE(card.isOpen());
    card.setOpen(true);
    CHECK(card.isOpen());
}

// WS-180 (b): sustituye a «thumbnail only on the full card ...»: el módulo no enseña la miniatura del editor (la
// dirección A usa la miniatura de trazo), aunque el modelo la traiga; el mecanismo (ThumbnailCache) sigue en pie.
TEST_CASE_METHOD(JuceFixture, "ws072 card: the editor thumbnail is carried but not shown; the sketch takes its place",
                 "[ws072][card]")
{
    PluginCard card;
    card.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    auto model = cardModel();
    model.thumbnail = juce::Image(juce::Image::ARGB, 128, 96, true);
    card.setModel(model);
    const auto& m = card.metrics();
    CHECK(card.model().thumbnail.isValid()); // el modelo la conserva

    card.setSize(320, m.cardFull);
    auto l = card.layout();
    CHECK_FALSE(l.sketch.isEmpty()); // la miniatura de trazo
    CHECK(l.sketch.getHeight() == 20);
    CHECK(l.text.getWidth() >= m.textMin);

    card.setForm(CardForm::Compact);
    card.setSize(320, m.cardCompact);
    CHECK_FALSE(card.layout().sketch.isEmpty()); // la forma compacta conserva la columna de identidad

    card.setForm(CardForm::Full);
    auto failed = model;
    failed.state = CardState::Failed;
    card.setModel(failed);
    card.setSize(320, m.cardFull);
    CHECK_FALSE(card.layout().sketch.isEmpty()); // el fallo lleva la placa de iniciales atenuada
}

TEST_CASE_METHOD(JuceFixture, "ws072 card: every state paints something in both themes and forms", "[ws072][card]")
{
    for (const auto mode : kThemes)
        for (const auto form : {CardForm::Full, CardForm::Compact})
            for (const auto st : {CardState::Active, CardState::Bypass, CardState::Loading, CardState::Failed,
                                  CardState::Sanitized, CardState::Inactive})
            {
                PluginCard card;
                card.setStyle(mode, Density::Normal, TextScale::Normal);
                card.setForm(form);
                auto model = cardModel(st);
                model.pinned = true;
                card.setModel(model);
                card.setSize(320, card.preferredHeight());
                const auto image = card.createComponentSnapshot(card.getLocalBounds(), true, 1.0f);
                CHECK(distinctColours(image) > 6);
            }
}

// --- Tarjeta «+N más» ---

TEST_CASE_METHOD(JuceFixture, "ws072 more card: summary text, destination and activation", "[ws072][more]")
{
    CHECK(moreTitleText(3) == "+3 m\xc3\xa1s");
    CHECK(morePositionsText({4, 5, 7}) == "4, 5, 7");
    CHECK(morePositionsText({}).empty());

    MoreCard card;
    card.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    MoreSummary s;
    s.hidden = 3;
    s.bypassed = 1;
    s.failed = 1;
    s.latencyMs = 2.4;
    s.positions = {4, 5, 7};
    card.setSummary(s);
    CHECK(card.preferredHeight() == card.metrics().cardCompact);
    CHECK(card.isInteractive());
    card.setSize(card.idealWidth(), card.preferredHeight());
    CHECK(card.contentFits());
    card.setSize(60, card.preferredHeight());
    CHECK_FALSE(card.contentFits());
    card.setSize(420, card.preferredHeight());
    const auto normal = card.createComponentSnapshot(card.getLocalBounds(), true, 1.0f);
    CHECK(distinctColours(normal) > 6);
    s.showMode = true;
    card.setSummary(s);
    CHECK(card.getTitle().contains("Cadena")); // WS-114 (b): con SHOW también abre la Cadena (en sólo lectura)
    int activated = 0;
    card.onActivate = [&] { ++activated; };
    CHECK(card.keyPressed(juce::KeyPress(juce::KeyPress::returnKey)));
    CHECK(activated == 1);
}

// --- Galería: páginas y auditoría de solapes ---

TEST_CASE_METHOD(JuceFixture, "ws072 gallery audit: no overlaps, touch targets or clipped texts on any page",
                 "[ws072][gallery][audit]")
{
    int audited = 0;
    int pages = 0;
    for (const auto d : kDensities)
        for (const auto mode : kThemes)
            for (const auto s : kScales)
                for (int p = 0; p < kDesignPageCount; ++p)
                {
                    DesignGallery gallery;
                    gallery.setStyle(mode, d, s);
                    gallery.setPage(static_cast<DesignPage>(p));
                    gallery.setSize(1280, 800);
                    ++pages;
                    INFO(DesignGallery::pageName(static_cast<DesignPage>(p))
                         << " / " << densityName(d) << " / " << textScaleName(s));
                    CHECK(gallery.contentHeight() > 100);
                    const auto items = gallery.auditedComponents();
                    for (std::size_t i = 0; i < items.size(); ++i)
                    {
                        auto* a = items[i];
                        ++audited;
                        const auto ra = gallery.getLocalArea(a, a->getLocalBounds());
                        CHECK(ra.getX() >= 0);
                        CHECK(ra.getRight() <= gallery.getWidth());
                        CHECK(a->contentFits());
                        if (a->isInteractive())
                        {
                            CHECK(a->getWidth() >= a->minTouchSide());
                            CHECK(a->getHeight() >= a->minTouchSide());
                        }
                        if (!a->isInteractive())
                            continue;
                        for (std::size_t j = i + 1; j < items.size(); ++j)
                        {
                            auto* b = items[j];
                            if (!b->isInteractive() || isAncestor(a, b) || isAncestor(b, a))
                                continue;
                            const auto inter = ra.getIntersection(gallery.getLocalArea(b, b->getLocalBounds()));
                            CHECK((inter.isEmpty() || inter.getWidth() <= 1 || inter.getHeight() <= 1));
                        }
                    }
                }
    CHECK(pages == 3 * 2 * 3 * kDesignPageCount);
    CHECK(audited > 1500);
}

TEST_CASE_METHOD(JuceFixture, "ws072 gallery: every page paints and grows with the text size", "[ws072][gallery]")
{
    for (int p = 0; p < kDesignPageCount; ++p)
    {
        DesignGallery normal;
        normal.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
        normal.setPage(static_cast<DesignPage>(p));
        normal.setSize(1280, 700);
        DesignGallery large;
        large.setStyle(ThemeMode::Dark, Density::Normal, TextScale::XLarge);
        large.setPage(static_cast<DesignPage>(p));
        large.setSize(1280, 700);
        INFO(DesignGallery::pageName(static_cast<DesignPage>(p)));
        CHECK(large.contentHeight() >= normal.contentHeight());
        normal.setSize(1280, normal.contentHeight());
        const auto image = normal.createComponentSnapshot(normal.getLocalBounds(), true, 1.0f);
        CHECK(distinctColours(image) > 8);
    }
    CHECK(std::string(DesignGallery::pageSlug(DesignPage::PluginCard)) == "tarjeta");
}

TEST_CASE_METHOD(JuceFixture, "ws072 gallery shell: the v2 page replaces the base page and keeps its buttons apart",
                 "[ws072][gallery]")
{
    GalleryOptions options;
    options.animate = false;
    Gallery shell(options);
    shell.setSize(1280, 720);
    shell.showDesignSystem(true);
    shell.setDesignPage(DesignPage::Output);
    CHECK(shell.designGallery().page() == DesignPage::Output);
    CHECK(shell.designGallery().getParentComponent() != nullptr); // dentro del Viewport

    for (const auto d : kDensities)
        for (const auto mode : kThemes)
            for (const auto s : kScales)
            {
                shell.setDensity(d);
                shell.setThemeMode(mode);
                shell.setTextScale(s);
                shell.setDesignPage(DesignPage::PluginCard);
                CHECK(shell.designGallery().contentHeight() > 100);
                std::vector<juce::Component*> buttons;
                for (auto* c : shell.getChildren())
                    if (c->isVisible() && dynamic_cast<WsButton*>(c) != nullptr)
                        buttons.push_back(c);
                CHECK(buttons.size() >= 9 + 7); // nueve paginas y siete botones de cabecera
                for (std::size_t i = 0; i < buttons.size(); ++i)
                {
                    CHECK(shell.getLocalBounds().contains(buttons[i]->getBounds()));
                    for (std::size_t j = i + 1; j < buttons.size(); ++j)
                        CHECK_FALSE(buttons[i]->getBounds().intersects(buttons[j]->getBounds()));
                }
            }
    shell.showDesignSystem(false);
    CHECK_FALSE(shell.designGallery().findParentComponentOfClass<juce::Viewport>()->isVisible());
}
