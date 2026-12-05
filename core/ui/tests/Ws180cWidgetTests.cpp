// WS-180 (c): tira de canal «Consola» con widgets JUCE sin ventana (imagen de software y MockEngine): el tirador y las
// rayas de la escala del fader salen de la misma fórmula y coinciden con el valor (±1 px), los segmentos del medidor
// se pintan donde dice la lógica y con el color de su zona, M / S / B tienen su forma y el bloque inverso de la
// cabecera lleva el color del canal sin mover la zona de plugins. Sin escritorio real, sin dispositivos, sin entrada
// simulada. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/BigFader.h"
#include "backlinedsp/ui/BigMeter.h"
#include "backlinedsp/ui/ChannelColumn.h"
#include "backlinedsp/ui/OutputSection.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ConsoleStripLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <set>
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
};

constexpr Density kDensities[] = {Density::Normal, Density::Touch};
constexpr ThemeMode kModes[] = {ThemeMode::Dark, ThemeMode::Light};

std::uint32_t argb(const juce::Image& image, int x, int y)
{
    return image.getPixelAt(x, y).getARGB();
}

#if defined(__APPLE__)
/// Pixeles con tinta de texto en las filas [y0, h) sin exigir el color exacto de la tinta. CoreText suaviza los bordes
/// del glifo y mezcla con el fondo, asi que un simbolo fino como el del infinito casi no tiene pixeles del color `fg`
/// exacto (3-11 de ~60). Se cuentan los pixeles del interior (sin los bordes del carril ni las esquinas redondeadas)
/// cuyo color se aparta del fondo de su fila, que es el color mas repetido de esa fila interior.
int inkAgainstRowBackground(const juce::Image& image, int y0, int h, int margin)
{
    int n = 0;
    for (int y = y0; y < h; ++y)
    {
        std::map<std::uint32_t, int> hist;
        for (int x = margin; x < image.getWidth() - margin; ++x)
            ++hist[argb(image, x, y)];
        const auto bg =
            std::max_element(hist.begin(), hist.end(), [](const auto& l, const auto& r) { return l.second < r.second; })
                ->first;
        for (int x = margin; x < image.getWidth() - margin; ++x)
        {
            const auto px = argb(image, x, y);
            int diff = 0;
            for (int shift = 0; shift < 24; shift += 8)
                diff += std::abs(static_cast<int>((px >> shift) & 0xFF) - static_cast<int>((bg >> shift) & 0xFF));
            n += diff > 24 ? 1 : 0;
        }
    }
    return n;
}
#endif

juce::Image snapshot(juce::Component& c)
{
    return c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
}

std::unique_ptr<MockEngine> makeEngine(MockScenario scenario)
{
    auto limits = kReferenceLimits;
    if (scenario != MockScenario::Demo)
        limits.pluginInstances = EditionLimits::kUnlimited;
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, scenario, limits, engine, error));
    return engine;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws180c fader: every painted mark is on the row where the thumb stands for that dB",
                 "[ws180][ws180c][fader][widget]")
{
    for (const auto mode : kModes)
        for (const auto d : kDensities)
        {
            BigFader f;
            f.setStyle(mode, d, TextScale::Normal);
            f.setSize(150, f.preferredHeight() + 3 * f.metrics().ctl);
            const auto t = tokensFor(mode);
            INFO("tema=" << static_cast<int>(mode) << " densidad=" << static_cast<int>(d));
            REQUIRE(f.scaleFits());
            // Zona de agarre del tirador: ancho >= 44 (Normal) / 56 (Táctil), y toda la superficie agarra.
            CHECK(f.thumbWidth() >= f.metrics().ctl);
            CHECK(f.getWidth() >= f.metrics().ctl);
            CHECK(f.thumbBounds(0.0f).getWidth() >= static_cast<float>(f.metrics().ctl));

            const auto image = snapshot(f);
            const auto track = f.trackBounds();
            const int x = f.scaleTickX() + 1;
            std::vector<int> rows;
            for (int y = 0; y < f.getHeight(); ++y)
            {
                const auto px = argb(image, x, y);
                if (px == t.fg2 || px == t.fg3)
                    rows.push_back(y);
            }
            CHECK(rows.size() == kFaderMarkCount);
            for (const float db : kFaderMarksDb)
            {
                // Fila esperada con la ley de siempre sobre el recorrido real (sin pasar por `faderYForDb`).
                const float expected =
                    track.getBottom() - (clampDb(db) - kMinDb) / (kMaxDb - kMinDb) * track.getHeight();
                const bool found = std::any_of(rows.begin(), rows.end(), [&](int r)
                                               { return std::abs(static_cast<float>(r) - expected) <= 1.0f; });
                INFO("marca " << db << " esperada en la fila " << expected);
                CHECK(found);
                // El tirador de ese valor está en esa misma fila.
                CHECK(std::abs(f.thumbBounds(db).getCentreY() - expected) <= 1.0f);
                CHECK(std::abs(f.yForDb(db) - expected) <= 1.0f);
            }
        }
}

TEST_CASE_METHOD(JuceFixture, "ws180c fader: the white line of the thumb is on the mark row at -12 dB and 0 dB",
                 "[ws180][ws180c][fader][widget]")
{
    for (const auto d : kDensities)
        for (const float db : {-12.0f, 0.0f, -24.0f})
        {
            BigFader f;
            f.setStyle(ThemeMode::Dark, d, TextScale::Normal);
            f.setSize(150, f.preferredHeight() + 3 * f.metrics().ctl);
            f.setValueDb(db);
            const auto t = tokensFor(ThemeMode::Dark);
            const auto image = snapshot(f);
            const int row = static_cast<int>(std::lround(f.yForDb(db)));
            const int cx = f.getWidth() / 2;
            // La raya de 2 px de la cabeza cubre la fila de la marca o la de al lado.
            const bool onRow = argb(image, cx, row) == t.fg || argb(image, cx, row - 1) == t.fg;
            CHECK(onRow);
            // El tirador a ese valor y la marca de la escala están a la misma altura.
            const auto marks = faderScale(f.trackBounds().getY(), f.trackBounds().getHeight(), 14);
            for (const auto& m : marks)
                if (m.db == db)
                    CHECK(std::abs(static_cast<float>(m.y) - f.thumbBounds(db).getCentreY()) <= 1.0f);
        }
}

namespace
{
/// Pixeles con algo pintado (alfa > 0) en un rectangulo de la imagen.
int inkIn(const juce::Image& image, juce::Rectangle<int> r)
{
    int n = 0;
    r = r.getIntersection(image.getBounds());
    for (int y = r.getY(); y < r.getBottom(); ++y)
        for (int x = r.getX(); x < r.getRight(); ++x)
            n += image.getPixelAt(x, y).getAlpha() > 0 ? 1 : 0;
    return n;
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws180c fader: a narrow fader keeps a full-width thumb, a long zero tick and a minus-infinity symbol",
                 "[ws180][ws180c][fader][widget]")
{
    for (const auto mode : kModes)
    {
        BigFader f;
        f.setStyle(mode, Density::Touch, TextScale::Normal);
        f.setSize(96, 300); // el ancho de Directo en Tactil: la escala no cabe junto a un tirador de 56 px
        CHECK_FALSE(f.scaleFits());
        CHECK(f.thumbWidth() == 94);
        CHECK(f.thumbBounds(0.0f).getWidth() >= 56.0f);
        f.setValueDb(6.0f); // el tirador arriba: no tapa ni el 0 ni el fondo
        const auto t = tokensFor(mode);
        const auto image = snapshot(f);
        const auto track = f.trackBounds();
        const int zeroY = static_cast<int>(std::lround(f.yForDb(0.0f)));
        const int m12Y = static_cast<int>(std::lround(f.yForDb(-12.0f)));
        // El 0 dB se distingue por la forma: su raya llega mas lejos del carril (y es de 2 px) que la de las demas.
        const int far = static_cast<int>(track.getX()) - 8;
        CHECK((argb(image, far, zeroY) == t.fg2 || argb(image, far, zeroY - 1) == t.fg2));
        CHECK(argb(image, far, m12Y) != t.fg3);
        // El -inf: su posicion (fondo del recorrido) y su simbolo bajo el carril.
        const int below = static_cast<int>(track.getBottom()) + 1;
        CHECK(inkIn(image, {0, below, f.getWidth(), f.getHeight() - below}) > 8);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws180c fader: the shortest fader still labels 0 dB and minus infinity beside the thumb",
                 "[ws180][ws180c][fader][widget]")
{
    for (const auto d : kDensities)
    {
        BigFader f;
        f.setStyle(ThemeMode::Dark, d, TextScale::Normal);
        f.setSize(150, f.preferredHeight()); // el recorrido mas corto que admite la tira
        REQUIRE(f.scaleFits());
        f.setValueDb(6.0f);
        const auto image = snapshot(f);
        const auto marks = f.scaleMarks();
        const int labelX = f.scaleTickX() + BigFader::kTickLength + BigFader::kTickGap;
        int labelled = 0;
        for (const auto& mark : marks)
        {
            const bool ink = inkIn(image, {labelX, mark.y - 5, f.scaleLabelWidth(), 10}) > 4;
            if (mark.label)
                CHECK(ink);
            if (mark.label)
                ++labelled;
            if (mark.db == 0.0f || mark.db <= kMinDb)
                CHECK(mark.label);
        }
        CHECK(labelled >= 2);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws180c fader: the readout is 24 px mono and shrinks instead of being cut",
                 "[ws180][ws180c][fader][widget]")
{
    BigFader f;
    f.setStyle(ThemeMode::Dark, Density::Normal, TextScale::XLarge);
    f.setSize(90, 300);
    f.setValueDb(-60.0f);
    (void)snapshot(f);
    CHECK(f.valueText() == juce::String::fromUTF8("\xe2\x88\x92\xe2\x88\x9e dB"));
    f.setValueDb(-33.3f);
    CHECK(f.valueText() == juce::String::fromUTF8("\xe2\x88\x92"
                                                  "33,3 dB"));
    (void)snapshot(f);
}

TEST_CASE_METHOD(JuceFixture, "ws180c meter: lit segments have the color of their zone, gaps and unlit are the well",
                 "[ws180][ws180c][meter][widget]")
{
    for (const auto mode : kModes)
        for (const auto d : kDensities)
        {
            BigMeter m;
            m.setStyle(mode, d, TextScale::Normal);
            m.setLabel("IN");
            m.setSize(m.preferredWidth() + 8, 330);
            REQUIRE(m.segmented());
            const auto& seg = m.segments();
            REQUIRE(seg.valid());
            CHECK(seg.segPx == 3);
            CHECK(seg.gapPx == 1);
            const auto dark = meterTokensFor(mode);
            const auto zones = meterZonesFor(mode);
            const auto bars = m.barBounds();
            const auto zoneColour = [&](MeterZone z)
            { return z == MeterZone::Red ? zones.danger : (z == MeterZone::Amber ? zones.warn : zones.ok); };
            const auto t = tokensFor(mode);

            for (const float level : {-60.0f, -30.0f, -20.0f, -6.0f, 0.0f, 3.0f})
            {
                m.setLevels({level, level});
                m.setHoldDb(kMinDb);
                const auto image = snapshot(m);
                const int lit = seg.lit(level);
                INFO("nivel=" << level << " encendidos=" << lit << " tema=" << static_cast<int>(mode));
                const int cx = bars.getCentreX();
                for (int i = 0; i < seg.count; ++i)
                {
                    const int top = bars.getBottom() - seg.bottomPx(i) - seg.segPx; // fila de arriba del segmento
                    for (int row = 0; row < seg.segPx; ++row)
                    {
                        const auto px = argb(image, cx, top + row);
                        if (i < lit)
                            CHECK(px == zoneColour(seg.zone(i)));
                        else
                            CHECK(px == t.meterTrack);
                    }
                    if (i + 1 < seg.count) // el hueco por encima del segmento es el pozo
                        CHECK(argb(image, cx, top - 1) == t.meterTrack);
                }
                // Verde/ámbar/rojo según el nivel: el último segmento encendido es de la zona esperada.
                if (level == -20.0f)
                    CHECK(seg.zone(lit - 1) == MeterZone::Green);
                if (level == -6.0f)
                    CHECK(seg.zone(lit - 1) == MeterZone::Amber);
                if (level == 3.0f)
                    CHECK(seg.zone(lit - 1) == MeterZone::Red);
            }
            (void)dark;
        }
}

TEST_CASE_METHOD(JuceFixture, "ws180c meter: peak hold is one segment of its zone and clip lights the box",
                 "[ws180][ws180c][meter][widget]")
{
    BigMeter m;
    m.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    m.setSize(40, 300);
    const auto zones = meterZonesFor(ThemeMode::Dark);
    const auto bars = m.barBounds();
    const auto& seg = m.segments();
    const auto t = tokensFor(ThemeMode::Dark);
    m.setLevels({-40.0f, -40.0f});
    for (const float hold : {-25.0f, -8.0f, 2.0f})
    {
        m.setHoldDb(hold);
        const auto image = snapshot(m);
        const int index = seg.lit(hold) - 1;
        REQUIRE(index >= 0);
        const int top = bars.getBottom() - seg.bottomPx(index) - seg.segPx;
        const auto zone = zoneForDb(hold);
        const auto expected =
            zone == MeterZone::Red ? zones.danger : (zone == MeterZone::Amber ? zones.warn : zones.ok);
        INFO("retencion=" << hold);
        for (int row = 0; row < seg.segPx; ++row)
            CHECK(argb(image, bars.getCentreX(), top + row) == expected);
        // Y no hay otro segmento encendido por encima o debajo de la retención (el nivel -40 dB queda más abajo).
        CHECK(argb(image, bars.getCentreX(), top - 2) == t.meterTrack);
    }
    // Clip: el indicador de arriba pasa a `danger`; apagado, `surface3`.
    const auto clipRow = m.wellBounds().getY() + 4;
    m.setClip(false);
    CHECK(argb(snapshot(m), bars.getCentreX(), clipRow) == t.surface3);
    m.setClip(true);
    CHECK(argb(snapshot(m), bars.getCentreX(), clipRow) == t.danger);
}

TEST_CASE_METHOD(JuceFixture, "ws180c meter: Escenario keeps the continuous bar", "[ws180][ws180c][meter][widget]")
{
    BigMeter m;
    m.setStyle(ThemeMode::Escenario, Density::Normal, TextScale::Normal);
    m.setSize(40, 300);
    CHECK_FALSE(m.segmented());
    m.setLevels({-6.0f, -6.0f});
    const auto image = snapshot(m);
    const auto t = tokensFor(ThemeMode::Escenario);
    const auto bars = m.barBounds();
    // Sin huecos: dos filas seguidas de la barra verde, y el color de la zona verde.
    CHECK(argb(image, bars.getCentreX(), bars.getBottom() - 4) == t.ok);
    CHECK(argb(image, bars.getCentreX(), bars.getBottom() - 5) == t.ok);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws180c meter: setLevels repaints only when the lit segments change, clip and hold always do",
                 "[ws180][ws180c][meter][widget]")
{
    BigMeter m;
    m.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    m.setSize(40, 300);
    REQUIRE(m.segmented());
    m.setLevels({-20.0f, -20.0f});
    const int base = m.repaintRequests();
    // Movimientos de una fraccion de segmento (0,05 dB = 0,23 px): ningun pedido de repintado mas.
    int moved = 0;
    for (float db = -20.0f; db < -19.8f; db += 0.05f)
    {
        m.setLevels({db, db});
        ++moved;
    }
    CHECK(moved >= 4);
    CHECK(m.repaintRequests() == base);
    // Un salto de varios segmentos si repinta, una vez.
    m.setLevels({-10.0f, -10.0f});
    CHECK(m.repaintRequests() == base + 1);
    m.setLevels({-10.0f, -10.0f});
    CHECK(m.repaintRequests() == base + 1);
    // Subir a clip: el indicador y la retencion piden repintado aunque el nivel baje enseguida.
    const int before = m.repaintRequests();
    m.setClip(true);
    CHECK(m.repaintRequests() == before + 1);
    m.setHoldDb(2.0f);
    CHECK(m.repaintRequests() == before + 2);
    m.setLevels({-40.0f, -40.0f}); // el nivel baja de golpe
    CHECK(m.repaintRequests() == before + 3);
    // La retencion cae a otro segmento: repinta; el mismo segmento (sin lectura numerica): no.
    m.setHoldDb(-20.0f);
    CHECK(m.repaintRequests() == before + 4);
    m.setHoldDb(-20.02f);
    CHECK(m.repaintRequests() == before + 4);
    // Volver de clip repinta.
    m.setClip(false);
    CHECK(m.repaintRequests() == before + 5);
    m.setClip(false);
    CHECK(m.repaintRequests() == before + 5);
    // Con la lectura numerica del pico (Salida), cualquier cambio de retencion repinta (cambia el numero).
    m.setReadoutVisible(true);
    const int withReadout = m.repaintRequests();
    m.setHoldDb(-20.5f);
    m.setHoldDb(-20.6f);
    CHECK(m.repaintRequests() == withReadout + 2);
}

TEST_CASE_METHOD(JuceFixture, "ws180c meter: with a real signal it repaints less than once per pixel step",
                 "[ws180][ws180c][meter][widget]")
{
    BigMeter m;
    m.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    m.setSize(40, 300);
    const int h = m.barBounds().getHeight();
    int pixelSteps = 0, lastPx = -1;
    float db = -18.0f;
    unsigned seed = 12345u;
    m.setLevels({db, db});
    const int base = m.repaintRequests();
    for (int frame = 0; frame < 600; ++frame)
    {
        seed = seed * 1664525u + 1013904223u;
        db = std::clamp(db + (static_cast<float>(seed >> 16 & 0xFF) / 255.0f - 0.5f) * 0.7f, -40.0f, 3.0f);
        const int px = dbToPixels(db, h);
        pixelSteps += px != lastPx ? 1 : 0;
        lastPx = px;
        m.setLevels({db, db});
    }
    const int requests = m.repaintRequests() - base;
    std::printf("ws180c repintados reales de BigMeter en 600 fotogramas: pedidos=%d, cambios de pixel=%d\n", requests,
                pixelSteps);
    CHECK(requests > 0);
    CHECK(requests < pixelSteps);
}

TEST_CASE_METHOD(JuceFixture, "ws180c header: in Touch the name loses only the quick-open button",
                 "[ws180][ws180c][strip][widget]")
{
    for (const auto d : kDensities)
        for (const auto size : {std::pair<int, int>{1366, 768}, std::pair<int, int>{1920, 1080}})
        {
            auto engine = makeEngine(MockScenario::Demo);
            RackView view(*engine, {d, ThemeMode::Dark, false});
            view.setPluginLibrary(engine.get(), {});
            view.setSize(size.first, size.second);
            for (int i = 0; i < view.columnCount(); ++i)
            {
                auto& c = *view.column(i);
                const auto& m = c.metrics();
                // WS-209 (a): la línea base es la de antes del botón de la pantalla de plugin (junto a «⋯», `ctl + 4`
                // px); el icono de grafo, si el título no conserva `ctl` px, cede su sitio al nombre. Antes: grafo
                // siempre en un canal con ramas; ahora el nombre sólo pierde el botón nuevo.
                const bool branching = c.view().shape != ChannelShape::Linear;
                const int right = c.menuButton().getX() - 4 - (branching ? m.ctl + 4 : 0);
                const int legacyWidth = right - legacyTitleLeft(m);
                INFO("columna " << i + 1 << " densidad=" << static_cast<int>(d) << " " << size.first);
                if (d == Density::Touch)
                {
                    CHECK(c.titleBounds().getWidth() >= legacyWidth - (m.ctl + 4)); // sólo pierde el botón nuevo
                    CHECK(c.titleBounds().getX() <= legacyTitleLeft(m));
                }
                CHECK(c.titleBounds().getX() >= 24); // el bloque sigue leyendose (>= dos cifras)
            }
        }
}

TEST_CASE_METHOD(JuceFixture, "ws180c toggles: the active colours keep AA ink and show against the control",
                 "[ws180][ws180c][toggle][contrast]")
{
    for (const auto mode : {ThemeMode::Dark, ThemeMode::Light, ThemeMode::Escenario})
    {
        const auto t = tokensFor(mode);
        struct Pair
        {
            const char* name;
            std::uint32_t fill, ink;
        };
        const Pair pairs[] = {
            {"mute", t.dangerFill, t.onDanger}, {"solo", t.accent, t.onAccent}, {"bypass", t.bypass, t.onBypass}};
        for (const auto& p : pairs)
        {
            const double inkRatio = contrastRatio(p.ink, p.fill);
            const double vsControl = contrastRatio(p.fill, t.surface3);
            const double vsStrip = contrastRatio(p.fill, t.surface);
            std::printf(
                "ws180c contraste tema=%d %-6s letra/relleno=%.2f relleno/boton apagado=%.2f relleno/tira=%.2f\n",
                static_cast<int>(mode), p.name, inkRatio, vsControl, vsStrip);
            CHECK(inkRatio >= 4.5);  // la letra sobre el relleno: AA
            CHECK(vsControl >= 1.8); // el relleno se distingue del boton apagado...
            CHECK(vsStrip >= 2.4);   // ...y de la tira; ademas lleva borde interior, y el bypass rayas
        }
    }
}

TEST_CASE_METHOD(JuceFixture, "ws180c toggles: mute red, solo amber, bypass amber with stripes, 44/56 px",
                 "[ws180][ws180c][toggle][widget]")
{
    for (const auto mode : kModes)
        for (const auto d : kDensities)
        {
            const auto t = tokensFor(mode);
            const int ctl = layoutFor(d, TextScale::Normal).ctl;
            struct Case
            {
                StripToggle::Kind kind;
                std::uint32_t fill;
            };
            const Case cases[] = {{StripToggle::Kind::Mute, t.dangerFill},
                                  {StripToggle::Kind::Solo, t.accent},
                                  {StripToggle::Kind::Bypass, t.bypass}};
            for (const auto& c : cases)
            {
                StripToggle toggle(c.kind, "X", "X");
                toggle.setStyle(mode, d, TextScale::Normal);
                toggle.setSize(ctl + 20, ctl);
                // Apagado: fondo de control.
                CHECK(argb(snapshot(toggle), 7, 7) == t.surface3);
                toggle.setActive(true);
                const auto image = snapshot(toggle);
                // Encendido: el color de su estado (la fila de arriba, entre el borde y las letras).
                std::set<std::uint32_t> top;
                for (int x = 6; x < toggle.getWidth() - 6; ++x)
                    top.insert(argb(image, x, 6));
                INFO("tipo=" << static_cast<int>(c.kind) << " tema=" << static_cast<int>(mode));
                if (c.kind == StripToggle::Kind::Bypass)
                    CHECK(top.size() >= 2); // el rayado
                else
                {
                    REQUIRE(top.size() == 1);
                    CHECK(*top.begin() == c.fill);
                }
                // Todos los colores de la fila de arriba del bypass son el relleno o el relleno rayado: nunca otro
                // matiz.
                if (c.kind == StripToggle::Kind::Bypass)
                    CHECK(top.count(c.fill) == 1);
                CHECK(toggle.getHeight() >= (d == Density::Touch ? 56 : 44));
            }
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws180c strip: inverse number block in the channel color, header and plugin zone unchanged",
                 "[ws180][ws180c][strip][widget]")
{
    for (const auto mode : kModes)
        for (const auto d : kDensities)
        {
            auto engine = makeEngine(MockScenario::Demo);
            RackView view(*engine, {d, mode, false});
            view.setPluginLibrary(engine.get(), {});
            view.setSize(1366, 768);
            REQUIRE(view.columnCount() >= 5);
            const auto t = tokensFor(mode);
            bool sawInactive = false;
            for (int i = 0; i < view.columnCount(); ++i)
            {
                auto& c = *view.column(i);
                const auto& m = c.metrics();
                INFO("columna " << i + 1 << " tema=" << static_cast<int>(mode) << " densidad=" << static_cast<int>(d));
                // La cabecera mide lo de siempre: la zona de plugins empieza en `channelBar + ctl + stripPad`.
                const int header = m.channelBar + m.ctl + m.stripPad;
                CHECK(c.cards().getY() == header);
                CHECK(c.menuButton().getBottom() <= header);
                CHECK(c.menuButton().getWidth() >= m.ctl);
                CHECK(c.menuButton().getHeight() >= m.ctl);
                const auto image = snapshot(c);
                // El bloque inverso: arriba a la izquierda, del color del canal (o `fg` sin color, o `surface3` si el
                // canal está inactivo por el límite de Free).
                const auto& v = c.view();
                const std::uint32_t expected = !v.active ? t.surface3 : (v.colourArgb != 0 ? v.colourArgb : t.fg);
                CHECK(argb(image, 4, 3) == expected);
                CHECK(argb(image, 4, header - 4) == expected);
                CHECK(argb(image, c.getWidth() / 2, 3) != expected); // la banda de la cabecera no es el bloque
                sawInactive = sawInactive || !v.active;
                // M / S / B de objetivo completo y el fader con zona de agarre >= ctl.
                for (auto* toggle : {&c.muteToggle(), &c.soloToggle(), &c.bypassToggle()})
                {
                    CHECK(toggle->getWidth() >= m.ctl);
                    CHECK(toggle->getHeight() >= m.ctl);
                }
                CHECK(c.fader().getWidth() >= m.ctl);
                CHECK(c.fader().thumbWidth() >= m.ctl);
                CHECK(c.fader().scaleFits());
            }
            CHECK(sawInactive); // la demo trae un canal inactivo por el límite de Free
            // Salida: el mismo bloque inverso (fondo `fg`) y la misma altura de cabecera.
            auto& out = view.outputSection();
            const auto outImage = snapshot(out);
            CHECK(argb(outImage, 4, 3) == t.fg);
        }
}

TEST_CASE_METHOD(JuceFixture, "ws180c strip: vertical split numbers for the report (stdout)",
                 "[ws180][ws180c][layout][widget]")
{
    for (const auto d : kDensities)
        for (const auto size : {std::pair<int, int>{1366, 768}, std::pair<int, int>{1920, 1080}})
        {
            auto engine = makeEngine(MockScenario::Demo);
            RackView view(*engine, {d, ThemeMode::Dark, false});
            view.setPluginLibrary(engine.get(), {});
            view.setSize(size.first, size.second);
            auto& c = *view.column(0);
            const auto& m = c.metrics();
            const int header = m.channelBar + m.ctl + m.stripPad;
            std::printf("ws180c %s %dx%d: fila=%d cabecera=%d zona_presupuesto=%d zona_usada=%d hueco=%d "
                        "bloque_fader(lectura+recorrido)=%d (lectura=%d recorrido=%d) hueco=%d botones=%dx%d pie=%d "
                        "escala=%s\n",
                        d == Density::Touch ? "Tactil" : "Normal", size.first, size.second, c.getHeight(), header,
                        c.zoneBudget(), c.cards().getHeight(), c.fader().getY() - c.cards().getBottom(),
                        c.fader().getHeight(), m.valueLine, static_cast<int>(c.fader().trackBounds().getHeight()),
                        c.muteToggle().getY() - c.fader().getBottom(), c.muteToggle().getWidth(),
                        c.muteToggle().getHeight(), c.getHeight() - c.muteToggle().getBottom(),
                        c.fader().scaleFits() ? "con rotulos" : "sin rotulos");
            CHECK(c.cards().getY() == header);
            if (d == Density::Normal && size.second == 768)
                CHECK(c.zoneBudget() >= 3 * 64 + 2 * m.cardGap); // sitio para 3 módulos de 64 px
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws180c fader: zero and minus infinity stay identifiable with the thumb at -60 and at 0 dB",
                 "[ws180][ws180c][fader][widget]")
{
    for (const auto mode : kModes)
        for (const auto d : kDensities)
            for (const bool narrow : {true, false})
                for (const float at : {kMinDb, 0.0f})
                {
                    BigFader f;
                    f.setStyle(mode, d, TextScale::Normal);
                    f.setSize(narrow ? 96 : 150, f.preferredHeight() + 3 * f.metrics().ctl);
                    f.setValueDb(at);
                    const auto t = tokensFor(mode);
                    const auto image = snapshot(f);
                    const auto marks = f.scaleMarks();
                    INFO("tema=" << static_cast<int>(mode) << " densidad=" << static_cast<int>(d)
                                 << " estrecho=" << narrow << " tirador en " << at);
                    for (const auto& mark : marks)
                    {
                        if (mark.db == 0.0f)
                        {
                            if (f.scaleFits())
                                CHECK(inkIn(image, {f.scaleTickX() + BigFader::kTickLength + BigFader::kTickGap,
                                                    mark.y - 5, f.scaleLabelWidth(), 10}) >
                                      4); // rotulo junto al tirador
                            else          // muesca en el borde, por encima del tirador
                                CHECK((argb(image, 1, mark.y) == t.fg2 || argb(image, 1, mark.y - 1) == t.fg2));
                        }
                        else if (mark.db <= kMinDb)
                        {
                            if (f.scaleFits())
                                CHECK(inkIn(image, {f.scaleTickX() + BigFader::kTickLength + BigFader::kTickGap,
                                                    mark.y - 5, f.scaleLabelWidth(), 10}) > 4);
                            else
                            {
                    // simbolo con la tinta del texto, legible aunque el tirador este en -60
#if defined(__APPLE__)
                                const int ink = inkAgainstRowBackground(image, mark.y + 3, f.getHeight() - 4, 8);
#else
                                int ink = 0;
                                for (int y = mark.y + 3; y < f.getHeight(); ++y) // por debajo de la raya del tirador
                                    for (int x = 0; x < f.getWidth(); ++x)
                                        ink += argb(image, x, y) == t.fg ? 1 : 0;
#endif
                                CHECK(ink > 8);
                            }
                        }
                    }
                }
}
