// WS-180 (c): tira de canal, fader y medidores de la dirección A «Consola». Lógica pura (sin JUCE): marcas de la escala
// del fader alineadas al recorrido real, segmentos de los medidores (número y color según el nivel), reparto vertical
// de la tira y textos de la cabecera. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/rack/ConsoleStripLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstdio>
#include <string>

using namespace backlinedsp::ui;

namespace
{
constexpr Density kDensities[] = {Density::Compact, Density::Normal, Density::Touch};
} // namespace

TEST_CASE("ws180c fader scale: every mark sits where the fader has that value", "[ws180][ws180c][fader]")
{
    for (const float top : {18.0f, 40.0f})
        for (const float height : {104.0f, 158.0f, 230.0f, 396.0f})
        {
            const auto marks = faderScale(top, height, 14);
            for (const auto& mark : marks)
            {
                // Independiente de `faderYForDb`: la ley de siempre (lineal en dB, -60..+6) sobre el recorrido real.
                const float bottom = top + height;
                const float expected =
                    bottom - (std::clamp(mark.db, kMinDb, kMaxDb) - kMinDb) / (kMaxDb - kMinDb) * height;
                INFO("db=" << mark.db << " alto=" << height);
                CHECK(std::abs(static_cast<float>(mark.y) - expected) <= 1.0f);
                // Y la inversa devuelve el valor (con el redondeo de una fila de píxel).
                const float db = faderDbForY(top, height, static_cast<float>(mark.y));
                CHECK(std::abs(db - mark.db) <= 66.0f / height + 0.01f);
            }
            // Orden de arriba abajo, +6 al tope del recorrido y −∞ al fondo.
            for (std::size_t i = 1; i < marks.size(); ++i)
                CHECK(marks[i].y > marks[i - 1].y);
            CHECK(marks.front().db == 6.0f);
            CHECK(marks.front().y == static_cast<int>(std::lround(top)));
            CHECK(marks.back().db == kMinDb);
            CHECK(marks.back().y == static_cast<int>(std::lround(top + height)));
        }
}

TEST_CASE("ws180c fader scale: the law is the one of always (linear in dB, -60 to +6)", "[ws180][ws180c][fader]")
{
    CHECK(kMinDb == -60.0f);
    CHECK(kMaxDb == 6.0f);
    // 0 dB está a 6/66 del tope; -12 a 18/66; el valor medio de la escala a la mitad.
    CHECK(std::abs(faderYForDb(0.0f, 660.0f, 0.0f) - 60.0f) < 1e-3f);
    CHECK(std::abs(faderYForDb(0.0f, 660.0f, -12.0f) - 180.0f) < 1e-3f);
    CHECK(std::abs(faderYForDb(0.0f, 660.0f, -27.0f) - 330.0f) < 1e-3f);
    // Fuera de rango se acota como el fader.
    CHECK(faderYForDb(0.0f, 660.0f, 40.0f) == 0.0f);
    CHECK(faderYForDb(0.0f, 660.0f, -400.0f) == 660.0f);
    // El clic (`faderDbForY`) y el tirador (`faderYForDb`) son inversos.
    for (const float db : {-60.0f, -48.0f, -24.0f, -12.5f, -6.0f, 0.0f, 3.3f, 6.0f})
        CHECK(std::abs(faderDbForY(10.0f, 200.0f, faderYForDb(10.0f, 200.0f, db)) - db) < 1e-3f);
}

TEST_CASE("ws180c fader scale: labels never overlap, 0 dB and minus infinity always have one", "[ws180][ws180c][fader]")
{
    for (const float height : {104.0f, 158.0f, 230.0f, 396.0f})
        for (const int gap : {13, 16, 20})
        {
            const auto marks = faderScale(20.0f, height, gap);
            bool zeroLabelled = false;
            for (std::size_t i = 0; i < marks.size(); ++i)
            {
                zeroLabelled = zeroLabelled || (marks[i].db == 0.0f && marks[i].label);
                for (std::size_t j = i + 1; j < marks.size(); ++j)
                    if (marks[i].label && marks[j].label)
                        CHECK(std::abs(marks[i].y - marks[j].y) >= gap);
            }
            CHECK(zeroLabelled);
            CHECK(marks.back().label); // el -inf (fondo del recorrido) tambien: 0 > -inf > -12 > -24 > +6 > -6 > -48
        }
    // El recorrido mas corto de Tactil a 768 (176 px) y el de Normal (104 px): 0 y -inf siempre llevan rotulo.
    for (const float height : {104.0f, 150.0f, 176.0f})
    {
        const auto marks = faderScale(20.0f, height, 16);
        for (const auto& m : marks)
            if (m.db == 0.0f || m.db <= kMinDb)
                CHECK(m.label);
    }
    // Con un recorrido largo caben todos los rótulos (sólo las marcas separadas más que el rótulo se quitan).
    const auto roomy = faderScale(20.0f, 396.0f, 14);
    for (const auto& m : roomy)
        CHECK(m.label);
}

TEST_CASE("ws180c fader scale: texts", "[ws180][ws180c][fader]")
{
    CHECK(faderMarkText(6.0f) == "+6");
    CHECK(faderMarkText(0.0f) == "0");
    CHECK(faderMarkText(-6.0f) == "\xe2\x88\x92"
                                  "6");
    CHECK(faderMarkText(-12.0f) == "\xe2\x88\x92"
                                   "12");
    CHECK(faderMarkText(-48.0f) == "\xe2\x88\x92"
                                   "48");
    CHECK(faderMarkText(kMinDb) == "\xe2\x88\x92\xe2\x88\x9e");
}

TEST_CASE("ws180c meter segments: count, zones and lit segments by level", "[ws180][ws180c][meter]")
{
    for (const int height : {60, 157, 300, 520})
        for (const auto& shape : {std::pair<int, int>{3, 1}, std::pair<int, int>{2, 1}})
        {
            const auto s = makeMeterSegments(height, shape.first, shape.second);
            INFO("alto=" << height << " segmento=" << shape.first);
            REQUIRE(s.valid());
            // Caben, y los de abajo no pisan los de arriba.
            CHECK(s.count * s.pitch - s.gapPx <= height);
            CHECK((s.count + 1) * s.pitch - s.gapPx > height);
            // Silencio: nada encendido. Techo de la escala: todo.
            CHECK(s.lit(kMinDb) == 0);
            CHECK(s.lit(kMaxDb) == s.count);
            // Más nivel nunca enciende menos, y las zonas no vuelven atrás.
            int previous = 0;
            for (float db = kMinDb; db <= kMaxDb; db += 0.5f)
            {
                CHECK(s.lit(db) >= previous);
                previous = s.lit(db);
            }
            for (int i = 1; i < s.count; ++i)
                CHECK(static_cast<int>(s.zone(i)) >= static_cast<int>(s.zone(i - 1)));
            // Los umbrales de siempre: verde por debajo de -12 dB, ámbar hasta 0 dBFS, rojo por encima.
            CHECK(s.amberPx == dbToPixels(kAmberFromDb, height));
            CHECK(s.redPx == dbToPixels(kRedFromDb, height));
            CHECK(s.zone(0) == MeterZone::Green);
            CHECK(s.zone(s.count - 1) == MeterZone::Red);
            CHECK(s.countIn(MeterZone::Green) + s.countIn(MeterZone::Amber) + s.countIn(MeterZone::Red) == s.count);
            for (int i = 0; i < s.count; ++i)
            {
                const double centre = s.bottomPx(i) + s.segPx / 2.0;
                if (s.zone(i) == MeterZone::Green)
                    CHECK(centre <= s.amberPx);
                else if (s.zone(i) == MeterZone::Amber)
                    CHECK((centre > s.amberPx && centre <= s.redPx));
                else
                    CHECK(centre > s.redPx);
            }
            // -20 dB: sólo verde. -6 dB: verde y ámbar, sin rojo. 0 dBFS no enciende rojo; +3 dB sí.
            const auto topZone = [&](float db) { return s.lit(db) > 0 ? s.zone(s.lit(db) - 1) : MeterZone::Green; };
            CHECK(topZone(-20.0f) == MeterZone::Green);
            CHECK(topZone(-6.0f) == MeterZone::Amber);
            CHECK(topZone(0.0f) != MeterZone::Red);
            if (height >= 157)
                CHECK(topZone(3.0f) == MeterZone::Red);
            CHECK(s.countIn(MeterZone::Red) >= 1);
        }
}

TEST_CASE("ws180c meter segments: too small a bar has no segments", "[ws180][ws180c][meter]")
{
    CHECK_FALSE(makeMeterSegments(0, 3, 1).valid());
    CHECK_FALSE(makeMeterSegments(2, 3, 1).valid());
    CHECK(makeMeterSegments(3, 3, 1).count == 1);
    CHECK(makeMeterSegments(7, 3, 1).count == 2);
    CHECK(makeMeterSegments(-5, 3, 1).count == 0);
    CHECK(makeMeterSegments(100, 3, 1).lit(0.0f) > 0);
}

TEST_CASE("ws180c strip blocks: the vertical split adds up and the header keeps its height", "[ws180][ws180c][layout]")
{
    for (const auto d : kDensities)
        for (const int client : {768, 1080})
        {
            const auto m = layoutFor(d, TextScale::Normal);
            const auto b = stripBlocks(m, client);
            INFO("densidad=" << static_cast<int>(d) << " alto=" << client);
            // La cabecera mide lo mismo que antes del rediseño (la barra de 4 px + la fila de título + el hueco): lo
            // que pierde la zona de plugins es 0 px.
            CHECK(b.header == 4 + m.ctl + m.stripPad);
            CHECK(b.header + b.pad + b.zone + b.readout + b.fader + b.buttons == b.rowHeight);
            CHECK(b.sum() == b.rowHeight);
            CHECK(b.zone >= 0);
            CHECK(b.fader >= m.faderMin);
            CHECK(b.fader <= m.faderMax);
            CHECK(b.buttons >= m.ctl);
            // `stripChrome` (el cromo que no es zona ni fader) sigue siendo la misma suma.
            CHECK(b.header + b.pad + b.readout + b.buttons == stripChrome(m));
        }
}

TEST_CASE("ws180c strip blocks: three modules of 64 px fit in Normal at 1366x768", "[ws180][ws180c][layout]")
{
    const auto m = layoutFor(Density::Normal, TextScale::Normal);
    const auto b = stripBlocks(m, 768);
    std::printf("ws180c bloques Normal 768: cabecera=%d zona=%d lectura=%d fader=%d botones=%d fila=%d\n", b.header,
                b.zone, b.readout, b.fader, b.buttons, b.rowHeight);
    CHECK(b.zone >= 3 * 64 + 2 * m.cardGap);
    // Cifras para el reporte: alto de cabecera, presupuesto de la zona de plugins, lectura, fader y botones.
    for (const auto d : {Density::Normal, Density::Touch})
        for (const int client : {768, 1080})
        {
            const auto mm = layoutFor(d, TextScale::Normal);
            const auto bb = stripBlocks(mm, client);
            std::printf("ws180c bloques %s %d: cabecera=%d hueco=%d zona=%d lectura=%d fader=%d botones=%d fila=%d "
                        "(3 modulos de 64 px = %d)\n",
                        d == Density::Touch ? "Tactil" : "Normal", client, bb.header, bb.pad, bb.zone, bb.readout,
                        bb.fader, bb.buttons, bb.rowHeight, 3 * 64 + 2 * mm.cardGap);
        }
}

TEST_CASE("ws180c captions: input and type under the channel name, outputs under Salida", "[ws180][ws180c][caption]")
{
    backlinedsp::ui::ChannelView mono;
    mono.in = {1};
    CHECK(stripOriginCaption(mono) == "Ent 1 \xc2\xb7 mono");
    backlinedsp::ui::ChannelView stereo;
    stereo.in = {3, 4};
    CHECK(stripOriginCaption(stereo) == "Ent 3-4 \xc2\xb7 est\xc3\xa9reo");
    backlinedsp::ui::ChannelView many;
    many.in = {1, 2, 3};
    CHECK(stripOriginCaption(many) == "Ent 1-3");
    backlinedsp::ui::ChannelView none;
    CHECK(stripOriginCaption(none) == "Sin entrada");
    backlinedsp::ui::ChannelView bus;
    bus.bus = true;
    CHECK(stripOriginCaption(bus) == "BUS \xc2\xb7 Env\xc3\xados");

    CHECK(outputCaption({1, 2}) == "Sal 1-2");
    CHECK(outputCaption({3}) == "Sal 3");
    CHECK(outputCaption({1, 3, 4}) == "Sal 1, 3, 4");
    CHECK(outputCaption({}) == "Sal -");
    CHECK(outputCaption({2, 1, 2}) == "Sal 1-2");
}
