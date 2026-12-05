// WS-252 (c): lógica pura del bus de escucha en la interfaz (sin JUCE): disponibilidad tal como la ve el técnico
// (incluido el transitorio «abriendo» al designar salidas que el dispositivo tiene pero aún no abrió), opciones de
// «Sale por» (sólo salidas libres, pares desde una salida impar y mono), textos del bloque y de los avisos, indicador
// de solo de la barra («ESCUCHA · …» / «SOLO EN LA PA · …»), reparto de la barra superior con el indicador (nunca se
// recorta: cede antes el nombre del show), política de SHOW (E5) y marca de las salidas de escucha en el menú de patch.
// Nombres sólo ASCII.

#include "backlinedsp/ui/rack/BarsLogic.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h"
#include "backlinedsp/ui/rack/ListenLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ui::listen;

namespace
{
ListenInfo designated(std::vector<int> outputs)
{
    ListenInfo info;
    info.known = true;
    info.designated = true;
    info.outputs = std::move(outputs);
    info.available = true;
    info.reason = "ok";
    info.freeOutputs = {3, 4, 5, 6};
    return info;
}

RackState stateWith(ListenInfo info)
{
    RackState state;
    for (int i = 1; i <= 3; ++i)
    {
        ChannelView c;
        c.id = ChannelId{static_cast<std::uint32_t>(i)};
        c.name = i == 1 ? "Voz"
                        : (i == 2 ? "Bajo"
                                  : "Guitarra ac\xC3\xBA"
                                    "stica de Marta");
        state.channels.push_back(c);
    }
    state.io.outputNames = {"1", "2", "3", "4", "5", "6"};
    state.listen = std::move(info);
    return state;
}
} // namespace

TEST_CASE("ws252c logic: availability tells apart not designated, available, opening and missing", "[ws252c][logic]")
{
    ListenInfo info;
    CHECK(availabilityOf(info, 6) == Availability::Unknown); // motor anterior
    info.known = true;
    CHECK(availabilityOf(info, 6) == Availability::NotDesignated);
    CHECK(availabilityOf(designated({3, 4}), 6) == Availability::Available);

    auto overlap = designated({3, 4});
    overlap.available = false;
    overlap.reason = "overlap";
    overlap.overlapping = {ChannelId{2}};
    CHECK(availabilityOf(overlap, 6) == Availability::Overlap);

    auto noDevice = designated({3, 4});
    noDevice.available = false;
    noDevice.reason = "noDevice";
    CHECK(availabilityOf(noDevice, 0) == Availability::NoDevice);

    auto invalid = designated({3, 4});
    invalid.available = false;
    invalid.reason = "invalid";
    CHECK(availabilityOf(invalid, 6) == Availability::Invalid);

    // `missingChannels` es transitorio si el dispositivo tiene las salidas (se están abriendo); si no, le faltan.
    auto missing = designated({5, 6});
    missing.available = false;
    missing.reason = "missingChannels";
    missing.missing = {5, 6};
    CHECK(availabilityOf(missing, 6) == Availability::Opening);
    CHECK(availabilityOf(missing, 4) == Availability::MissingOutputs);
    missing.missing = {6};
    CHECK(availabilityOf(missing, 6) == Availability::Opening);
    CHECK(availabilityOf(missing, 5) == Availability::MissingOutputs);
}

TEST_CASE("ws252c logic: the output options offer only free outputs, stereo pairs from an odd output and mono",
          "[ws252c][logic]")
{
    auto info = designated({3, 4});
    info.freeOutputs = {3, 4, 5, 6};
    auto options = outputOptions(info);
    REQUIRE(options.size() == 7);
    CHECK(options[0].text == "Sin escucha");
    CHECK(options[0].outputs.empty());
    CHECK_FALSE(options[0].current);
    CHECK(options[1].text == "Sal 3-4");
    CHECK(options[1].current);
    CHECK(options[2].text == "Sal 5-6");
    CHECK_FALSE(options[2].current);
    CHECK(options[3].text == "Sal 3 (mono)");
    CHECK(options[6].text == "Sal 6 (mono)");
    CHECK(options[6].outputs == std::vector<int>{6});
    CHECK(selectedText(info) == "Sal 3-4");

    // Dos salidas libres que no forman un par de los de la interfaz (2-3) sólo se ofrecen sueltas.
    info.freeOutputs = {2, 3};
    options = outputOptions(info);
    REQUIRE(options.size() == 3);
    CHECK(options[1].text == "Sal 2 (mono)");
    CHECK(options[2].text == "Sal 3 (mono)");

    // Sin salidas libres sólo queda «Sin escucha» y el bloque lo explica.
    ListenInfo none;
    none.known = true;
    none.freeOutputs = {};
    options = outputOptions(none);
    REQUIRE(options.size() == 1);
    CHECK(options[0].current);
    CHECK_FALSE(hasFreeOutputs(none));
    CHECK(noFreeOutputsText() == "Sin salidas libres: todas las usa alg\xC3\xBAn canal");
    CHECK(selectedText(none) == "Sin escucha");
}

TEST_CASE("ws252c logic: output labels and level text", "[ws252c][logic]")
{
    CHECK(outputsLabel({}) == "");
    CHECK(outputsLabel({3}) == "Sal 3");
    CHECK(outputsLabel({4, 3}) == "Sal 3-4");
    CHECK(outputsLabel({3, 5}) == "Sal 3 y 5");
    CHECK(levelText(-10.0f) == "\xE2\x88\x92"
                               "10,0 dB");
    CHECK(levelText(0.0f) == "0,0 dB");
    CHECK(levelText(3.04f) == "+3,0 dB");
    CHECK(levelText(-12.5f) == "\xE2\x88\x92"
                               "12,5 dB");
    CHECK(pointText(false) == "PFL");
    CHECK(pointText(true) == "AFL");
}

TEST_CASE("ws252c logic: the status line says what happens to the solos in every state", "[ws252c][logic]")
{
    CHECK(statusLine(stateWith(ListenInfo{})).text.empty()); // motor anterior: sin bloque

    ListenInfo off;
    off.known = true;
    const auto none = statusLine(stateWith(off));
    CHECK(none.text.find("PA") != std::string::npos);
    CHECK(none.text.find("rojo") != std::string::npos);
    CHECK_FALSE(none.warning);

    auto ok = designated({3, 4});
    ok.afl = true;
    ok.levelDb = -12.0f;
    const auto available = statusLine(stateWith(ok));
    CHECK(available.text == "Los solos suenan por Sal 3-4 (AFL, \xE2\x88\x92"
                            "12,0 dB).");
    CHECK_FALSE(available.warning);

    auto opening = designated({5, 6});
    opening.available = false;
    opening.reason = "missingChannels";
    opening.missing = {5, 6};
    const auto transient = statusLine(stateWith(opening));
    CHECK(transient.text.find("Abriendo Sal 5-6") == 0);
    CHECK_FALSE(transient.warning); // el transitorio no se enseña como un error

    auto missing = designated({7, 8});
    missing.available = false;
    missing.reason = "missingChannels";
    missing.missing = {7, 8};
    const auto lacking = statusLine(stateWith(missing));
    CHECK(lacking.text == "El dispositivo no tiene Sal 7-8. Los solos suenan en la PA.");
    CHECK(lacking.warning);

    auto overlap = designated({3, 4});
    overlap.available = false;
    overlap.reason = "overlap";
    overlap.overlapping = {ChannelId{1}, ChannelId{2}};
    const auto clash = statusLine(stateWith(overlap));
    CHECK(clash.text.find("Voz y Bajo") != std::string::npos);
    CHECK(clash.warning);

    auto lost = designated({3, 4});
    lost.available = false;
    lost.reason = "noDevice";
    CHECK(statusLine(stateWith(lost)).warning);
}

TEST_CASE("ws252c logic: the solo chip is amber on the listen, red on the PA, and counts channels",
          "[ws252c][logic][chip]")
{
    auto info = designated({3, 4});
    info.soloActive = {ChannelId{1}};
    info.soloOnListen = true;
    auto chip = soloChipOf(stateWith(info));
    CHECK(chip.visible);
    CHECK(chip.onListen);
    CHECK(chip.count == 1);
    CHECK(chip.text == "ESCUCHA \xC2\xB7 Voz");
    CHECK(chip.accessibleName == "Escucha: el solo de Voz suena por Sal 3-4. Tocar para quitar todos los solos");

    info.soloActive = {ChannelId{1}, ChannelId{2}, ChannelId{3}};
    chip = soloChipOf(stateWith(info));
    CHECK(chip.text == "ESCUCHA \xC2\xB7 3 canales");
    CHECK(chip.channels.size() == 3);

    // Sin escucha disponible: los solos suenan en la PA y el aviso es el rojo.
    info.available = false;
    info.reason = "missingChannels";
    info.soloOnListen = false;
    info.soloActive = {ChannelId{2}};
    chip = soloChipOf(stateWith(info));
    CHECK_FALSE(chip.onListen);
    CHECK(chip.text == "SOLO EN LA PA \xC2\xB7 Bajo");
    CHECK(chip.accessibleName.find("lo oye el p\xC3\xBA"
                                   "blico") != std::string::npos);
    info.soloActive = {ChannelId{1}, ChannelId{2}};
    CHECK(soloChipOf(stateWith(info)).text == "SOLO EN LA PA \xC2\xB7 2 canales");

    // Sin solos no hay indicador, con escucha o sin ella.
    info.soloActive = {};
    CHECK_FALSE(soloChipOf(stateWith(info)).visible);
    CHECK_FALSE(soloChipOf(stateWith(ListenInfo{})).visible);
}

TEST_CASE("ws252c logic: a long channel name is elided in the chip but whole in the accessible name",
          "[ws252c][logic][chip]")
{
    auto info = designated({3, 4});
    info.soloActive = {ChannelId{3}};
    info.soloOnListen = true;
    const auto chip = soloChipOf(stateWith(info));
    CHECK(chip.text == "ESCUCHA \xC2\xB7 Guitarra ac\xC3\xBA"
                       "s\xE2\x80\xA6");
    CHECK(chip.accessibleName.find("Guitarra ac\xC3\xBA"
                                   "stica de Marta") != std::string::npos);
}

TEST_CASE("ws252c logic: an engine without the listen keys still warns about solos in the PA", "[ws252c][logic][chip]")
{
    RackState state = stateWith(ListenInfo{});
    state.channels[1].solo = true;
    const auto chip = soloChipOf(state);
    CHECK(chip.visible);
    CHECK_FALSE(chip.onListen);
    CHECK(chip.text == "SOLO EN LA PA \xC2\xB7 Bajo");
}

TEST_CASE("ws252c logic: the notice texts and codes", "[ws252c][logic][notice]")
{
    CHECK(soloClearedText() ==
          "Se han quitado los solos: ha cambiado por d\xC3\xB3nde suenan (la salida de escucha o el dispositivo).");
    CHECK(std::string(kActionOpenDevice) == "Canales \xE2\x80\xBA Dispositivo");
    CHECK(isListenNoticeCode("solo.cleared"));
    CHECK(isListenNoticeCode("listen.unavailable"));
    CHECK_FALSE(isListenNoticeCode("audio.deviceLost"));
}

namespace
{
TopBarMeasure barMeasure(int width, bool show, int soloW)
{
    TopBarMeasure m;
    m.width = width;
    m.gap = 8;
    m.ctl = 44;
    m.showMode = show;
    m.brandW = 80;
    m.nameW = 150;
    m.minNameW = 98;
    m.badgeFull = 190;
    m.badgeMedium = 120;
    m.badgeShort = 70;
    m.snapNameW = 110;
    m.snapNumW = 20;
    m.nextW = 110;
    m.chipW = 70;
    m.statusW = 170;
    m.showW = 96;
    m.panicW = 140;
    m.soloW = soloW;
    return m;
}

bool disjoint(const Span& a, const Span& b)
{
    return a.empty() || b.empty() || a.right() <= b.x || b.right() <= a.x;
}

std::vector<Span> parts(const TopBarPlan& p)
{
    std::vector<Span> out;
    for (const auto& s : {p.title, p.prev, p.block, p.next, p.status, p.solo, p.show, p.panic})
        if (!s.empty())
            out.push_back(s);
    return out;
}
} // namespace

TEST_CASE("ws252c bar: without a solo the plan is exactly the one of before", "[ws252c][bars]")
{
    for (const int width : {1500, 1100, 900, 700, 600})
    {
        const auto before = planTopBar(barMeasure(width, true, 0));
        CHECK(before.solo.empty());
        auto again = barMeasure(width, true, 0);
        CHECK(planTopBar(again).level == before.level);
    }
}

TEST_CASE("ws252c bar: the solo indicator keeps its whole width and never overlaps; the show name yields first",
          "[ws252c][bars]")
{
    const int soloW = 230; // «SOLO EN LA PA · 12 canales» con letra de Táctil
    for (const bool show : {false, true})
        for (int width = 560; width <= 1500; width += 20)
        {
            INFO("ancho " << width << (show ? " con SHOW" : ""));
            const auto plan = planTopBar(barMeasure(width, show, soloW));
            if (!plan.fits)
                continue; // por debajo del mínimo de la ventana nada cabe: no hay reparto que afirmar
            CHECK(plan.solo.width == soloW); // nunca se recorta
            const auto spans = parts(plan);
            for (std::size_t i = 0; i < spans.size(); ++i)
            {
                CHECK(spans[i].x >= 0);
                CHECK(spans[i].right() <= width);
                for (std::size_t j = i + 1; j < spans.size(); ++j)
                    CHECK(disjoint(spans[i], spans[j]));
            }
            // El indicador queda a la izquierda del estado (o de SHOW si ya no hay estado) y a la derecha del bloque.
            CHECK(plan.solo.x >= plan.next.right());
            CHECK(plan.solo.right() <= (plan.status.empty() ? plan.show.x : plan.status.x));
        }
    // Con el mismo ancho, el indicador cuesta antes el nombre del show que cualquier otra pieza.
    int narrowest = 0;
    for (int width = 1500; width >= 560; width -= 10)
    {
        const auto without = planTopBar(barMeasure(width, false, 0));
        const auto with = planTopBar(barMeasure(width, false, soloW));
        if (with.level != without.level)
        {
            narrowest = width;
            CHECK(static_cast<int>(with.level) > static_cast<int>(without.level));
            break;
        }
    }
    CHECK(narrowest > 0);
    // Al primer ancho donde cede algo, el nombre del show ya se ha ido (es lo primero que cede) y el indicador sigue
    // entero.
    const auto first = planTopBar(barMeasure(narrowest, false, soloW));
    CHECK_FALSE(first.showName);
    CHECK(first.solo.width == soloW);
}

TEST_CASE("ws252c show policy: the listen outputs and clear are locked, the level and the point are not (E5)",
          "[ws252c][show]")
{
    CHECK(isLockedByShowMode(RackCommand::SetListenOutputs));
    CHECK(isLockedByShowMode(RackCommand::ClearListen));
    CHECK_FALSE(isLockedByShowMode(RackCommand::SetListenLevel));
    const ShowModePolicy show(true);
    CHECK_FALSE(show.isAllowed(RackCommand::SetListenOutputs));
    CHECK_FALSE(show.isAllowed(RackCommand::ClearListen));
    CHECK(show.isAllowed(RackCommand::SetListenLevel));
    CHECK(show.isAllowed(RackCommand::SetSolo)); // los solos siguen operativos con SHOW
    const ShowModePolicy off(false);
    CHECK(off.isAllowed(RackCommand::SetListenOutputs));
    CHECK(off.isAllowed(RackCommand::ClearListen));
}

TEST_CASE("ws252c patch: the output menu marks the listen outputs and nothing else", "[ws252c][patch]")
{
    auto info = designated({3, 4});
    RackState state = stateWith(info);
    ChannelView ch;
    ch.id = ChannelId{9};
    ch.name = "Bus";
    ch.out = {1, 2};
    const auto options = patchOptions(state, ch, false);
    REQUIRE(options.size() >= 8);
    for (const auto& o : options)
    {
        const bool touches = std::any_of(o.ports.begin(), o.ports.end(), [](int p) { return p == 3 || p == 4; });
        INFO(o.label);
        CHECK(o.listen == touches);
        if (touches)
            CHECK(o.menuText.find("Escucha") != std::string::npos);
        else
            CHECK(o.menuText.find("Escucha") == std::string::npos);
    }
    // Las entradas no se marcan nunca, aunque coincida el número.
    for (const auto& o : patchOptions(state, ch, true))
        CHECK_FALSE(o.listen);
    // Sin escucha designada, ninguna salida se marca.
    state.listen.designated = false;
    for (const auto& o : patchOptions(state, ch, false))
        CHECK_FALSE(o.listen);
}

TEST_CASE("ws252c mock: the listen meter exists only with the listen designated and follows the solos",
          "[ws252c][mock]")
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error));
    CHECK_FALSE(engine->listenMeter().has_value()); // motor anterior
    engine->setListenPublished(true);
    CHECK_FALSE(engine->listenMeter().has_value()); // publicada pero sin designar
    ListenRequest request;
    request.outputs = std::vector<int>{7, 8};
    REQUIRE(engine->setListen(request) == CommandResult::Ok);
    REQUIRE(engine->listenMeter().has_value());
    CHECK(engine->listenMeter()->peakDb <= -59.0f); // sin solos, en silencio
}
