// WS-153: lado main de los cortes de audio (XrunTracker) con reloj inyectado: clasificación de los eventos del
// callback, hora de pared, fusión con el contador del driver (en los dos órdenes), cortes propios del driver, gracia
// del driver y tope de pendientes. También el analizador de BACKLINEDSP_SIM_FAULTS y el callback real
// (AudioCallbackCore) llevando la clase, el periodo y el tiempo desde el arranque en cada evento. Sin dispositivo.
// Nombres en ASCII (ctest).

#include "audio/AudioCallbackCore.h"
#include "audio/SimulatedAudioEngine.h"
#include "audio/XrunTracker.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::audio_detail;
using Catch::Matchers::WithinAbs;

namespace
{
constexpr std::int64_t kMs = 1'000'000;
constexpr std::int64_t kWallBase = 1'762'978'443'000; // ms desde 1970: 2026-11-12

/// Instante `ms` del reloj monótono de la prueba con su hora de pared.
XrunTracker::Now at(std::int64_t ms)
{
    return XrunTracker::Now{ms * kMs, kWallBase + ms};
}

EngineEvent gapEvent(std::int64_t ms, std::int64_t intervalMs, XrunClass cls, std::int64_t sinceStartMs = 0)
{
    return EngineEvent{EngineEventKind::CallbackGap, cls, 0, ms * kMs, intervalMs * kMs, 10 * kMs, sinceStartMs * kMs};
}

EngineEvent overrunEvent(std::int64_t ms, std::int64_t durationMs, XrunClass cls)
{
    return EngineEvent{EngineEventKind::Overrun, cls, 0, ms * kMs, durationMs * kMs, 10 * kMs, 0};
}

/// Reloj del callback para la prueba: inicio y fin de cada process().
struct Ws153Clock
{
    static inline std::int64_t start = 0;
    static inline std::int64_t duration = 0;
    static inline bool end = false;
    static std::int64_t read() noexcept
    {
        const bool isEnd = end;
        end = !end;
        return isEnd ? start + duration : start;
    }
};

std::vector<XrunCut> takeAll(XrunTracker& tracker)
{
    std::vector<XrunCut> cuts;
    tracker.take(cuts);
    return cuts;
}
} // namespace

TEST_CASE("ws153 tracker: callback events become cuts with wall time, value, period and time since start",
          "[audio][xruns][ws153]")
{
    XrunTracker tracker;
    tracker.restart(0, at(0));
    tracker.onEvent(EngineEvent{EngineEventKind::StreamStarted, XrunClass::None, 0, 100 * kMs, 0, 0, 0}, at(100));
    tracker.onEvent(gapEvent(5'000, 31, XrunClass::Late, 4'900), at(5'050));
    tracker.onEvent(overrunEvent(5'100, 14, XrunClass::Overload), at(5'150));
    tracker.onEvent(gapEvent(5'200, 26, XrunClass::None), at(5'250)); // consecuencia: no es un corte
    tracker.onEvent(gapEvent(5'300, 1'500, XrunClass::Interruption), at(5'350));
    const auto cuts = takeAll(tracker);
    REQUIRE(cuts.size() == 3);
    CHECK(cuts[0].kind == XrunKind::Late);
    CHECK(cuts[0].source == XrunSource::Gap);
    CHECK(cuts[0].wallTimeMs == kWallBase + 5'000);
    CHECK_THAT(cuts[0].valueMs, WithinAbs(31.0, 1e-9));
    CHECK_THAT(cuts[0].periodMs, WithinAbs(10.0, 1e-9));
    CHECK_THAT(cuts[0].msSinceStreamStart, WithinAbs(4'900.0, 1e-9));
    CHECK(cuts[1].kind == XrunKind::Overload);
    CHECK(cuts[1].source == XrunSource::Callback);
    CHECK_THAT(cuts[1].valueMs, WithinAbs(14.0, 1e-9));
    CHECK(cuts[2].kind == XrunKind::Interruption);
    CHECK(takeAll(tracker).empty()); // take() vacía
    CHECK(tracker.driverCuts() == 0);
}

TEST_CASE("ws153 tracker: a driver xrun near a callback cut is the same event, in either order",
          "[audio][xruns][ws153]")
{
    XrunTracker tracker;
    tracker.restart(5, at(0)); // el driver ya llevaba 5 al abrir
    tracker.onDriverCount(5, at(1'000));

    SECTION("the cut arrives first")
    {
        tracker.onEvent(gapEvent(1'020, 40, XrunClass::Late), at(1'030));
        tracker.onDriverCount(6, at(1'050)); // incremento en (1 000, 1 050]: junto al corte
        tracker.settle(at(2'000));
        const auto cuts = takeAll(tracker);
        REQUIRE(cuts.size() == 1);
        CHECK(cuts[0].kind == XrunKind::Late);
        CHECK(cuts[0].driverXruns == 1);
    }
    SECTION("the driver count is read first")
    {
        tracker.onDriverCount(7, at(1'050)); // dos, leídos antes de vaciar el evento del callback
        CHECK(tracker.pendingDriverReads() == 1);
        tracker.onEvent(gapEvent(1'040, 40, XrunClass::Late), at(1'100));
        CHECK(tracker.pendingDriverReads() == 0);
        tracker.settle(at(2'000));
        const auto cuts = takeAll(tracker);
        REQUIRE(cuts.size() == 1);
        CHECK(cuts[0].driverXruns == 2);
    }
    SECTION("a cut already handed to main still absorbs a later driver xrun")
    {
        tracker.onEvent(gapEvent(1'020, 40, XrunClass::Late), at(1'030));
        CHECK(takeAll(tracker).size() == 1);
        tracker.onDriverCount(6, at(1'200));
        tracker.settle(at(2'000));
        CHECK(takeAll(tracker).empty());
    }
    CHECK(tracker.driverCuts() == 0); // nunca cuenta dos veces
}

TEST_CASE("ws153 tracker: a lone driver xrun becomes a driver cut once its window has passed", "[audio][xruns][ws153]")
{
    XrunTracker tracker;
    tracker.restart(0, at(0));
    tracker.onEvent(EngineEvent{EngineEventKind::StreamStarted, XrunClass::None, 0, 0, 0, 0, 0}, at(0));
    tracker.onDriverCount(0, at(9'000));
    tracker.onDriverCount(1, at(9'050));
    tracker.onDriverCount(3, at(9'100)); // lectura seguida del mismo parón: un solo corte con 3 xruns
    tracker.settle(at(9'200));           // la ventana (250 ms) aún no pasó
    CHECK(takeAll(tracker).empty());
    CHECK(tracker.driverCuts() == 0);
    tracker.settle(at(9'400));
    const auto cuts = takeAll(tracker);
    REQUIRE(cuts.size() == 1);
    CHECK(cuts[0].kind == XrunKind::Driver);
    CHECK(cuts[0].source == XrunSource::Driver);
    CHECK(cuts[0].driverXruns == 3);
    CHECK(cuts[0].wallTimeMs == kWallBase + 9'100);
    CHECK_THAT(cuts[0].msSinceStreamStart, WithinAbs(9'100.0, 1e-9));
    CHECK(tracker.driverCuts() == 1);

    // Un incremento lejos de cualquier corte, pero dentro de la gracia de un arranque nuevo: al arrancar.
    tracker.onEvent(EngineEvent{EngineEventKind::StreamStarted, XrunClass::None, 0, 20'000 * kMs, 0, 0, 0}, at(20'000));
    tracker.onDriverCount(4, at(20'500));
    tracker.settle(at(21'000));
    const auto startup = takeAll(tracker);
    REQUIRE(startup.size() == 1);
    CHECK(startup[0].kind == XrunKind::Startup);
    CHECK(tracker.startupDriverXruns() == 1);
    CHECK(tracker.driverCuts() == 1);

    // resetCounters: contadores a cero; un driver que pone su contador a cero es una referencia nueva, no un corte.
    tracker.resetCounters();
    CHECK(tracker.driverCuts() == 0);
    CHECK(tracker.startupDriverXruns() == 0);
    tracker.onDriverCount(0, at(30'000));
    tracker.settle(at(31'000));
    CHECK(takeAll(tracker).empty());
    tracker.onDriverCount(-1, at(32'000)); // el driver no informa: se ignora
    CHECK(tracker.pendingDriverReads() == 0);
}

TEST_CASE("ws153 tracker: the pending list is bounded and every cut that never reaches main is counted as lost",
          "[audio][xruns][ws153]")
{
    XrunTracker tracker;
    tracker.restart(0, at(0));
    for (std::size_t i = 0; i < kXrunPendingCutsMax + 10; ++i)
        tracker.onEvent(overrunEvent(1'000 + static_cast<std::int64_t>(i), 12, XrunClass::Overload), at(5'000));
    CHECK(tracker.lostCuts() == 10);
    std::vector<XrunCut> cuts;
    CHECK(tracker.take(cuts) == kXrunPendingCutsMax);
    CHECK(cuts.front().monotonicNs == 1'010 * kMs); // se perdieron los más antiguos

    // Reapertura con dos cortes reales sin entregar (el stream ya estaba dado por bueno): se pierden y se cuentan.
    tracker.onEvent(overrunEvent(6'000, 12, XrunClass::Overload), at(6'000));
    tracker.onEvent(gapEvent(6'050, 40, XrunClass::Late), at(6'060));
    tracker.restart(0, at(6'100), XrunTracker::PendingCuts::CountAsLost);
    CHECK(takeAll(tracker).empty());
    CHECK(tracker.lostCuts() == 12); // acumulado: ni restart() ni resetCounters() lo ponen a cero
    tracker.resetCounters();
    CHECK(tracker.lostCuts() == 12);

    // Los de la sonda de apertura se descartan al dar el dispositivo por bueno sin contar como perdidos: por diseño
    // nunca cuentan.
    tracker.onEvent(gapEvent(7'000, 40, XrunClass::Startup), at(7'010));
    tracker.onEvent(overrunEvent(7'100, 12, XrunClass::Startup), at(7'110));
    tracker.restart(0, at(7'200), XrunTracker::PendingCuts::DiscardProbe);
    CHECK(takeAll(tracker).empty());
    CHECK(tracker.lostCuts() == 12);
    tracker.restart(0, at(7'300)); // sin pendientes: nada que contar
    CHECK(tracker.lostCuts() == 12);
}

TEST_CASE("ws153 callback: each event carries its class, period and time since the stream started",
          "[audio][callback][ws153]")
{
    AudioCallbackCore core(&Ws153Clock::read);
    const int active[] = {0};
    core.prepare(RenderSpec{48000.0, 480, 1, 1}, active, active);
    core.aboutToStart();
    std::vector<float> in0(480, 0.0f), out0(480, 0.0f);
    const float* in[] = {in0.data()};
    float* out[] = {out0.data()};
    const auto run = [&](std::int64_t startMs, std::int64_t durationMs)
    {
        Ws153Clock::start = startMs * kMs;
        Ws153Clock::duration = durationMs * kMs;
        Ws153Clock::end = false;
        core.process(in, 1, out, 1, 480, 0);
    };
    run(1'000, 1);  // arranque: StreamStarted, gracia hasta 3 000 ms
    run(1'040, 12); // dentro de la gracia: hueco de 40 ms y sobrecarga -> los dos «al arrancar»
    run(4'000, 1);  // 2,96 s después: interrupción
    run(4'030, 1);  // hueco de 30 ms fuera de la gracia: tardía

    std::vector<EngineEvent> events;
    EngineEvent e;
    while (core.popEvent(e))
        events.push_back(e);
    REQUIRE(events.size() == 5);
    CHECK(events[0].kind == EngineEventKind::StreamStarted);
    CHECK(events[1].kind == EngineEventKind::CallbackGap); // el hueco va antes que la sobrecarga del mismo callback
    CHECK(events[1].xrunClass == XrunClass::Startup);
    CHECK(events[1].sinceStreamStartNs == 40 * kMs);
    CHECK(events[1].periodNs == 10 * kMs);
    CHECK(events[2].kind == EngineEventKind::Overrun);
    CHECK(events[2].xrunClass == XrunClass::Startup);
    CHECK(events[3].xrunClass == XrunClass::Interruption);
    CHECK(events[4].xrunClass == XrunClass::Late);
    CHECK(events[4].sinceStreamStartNs == 3'030 * kMs);
    const auto x = core.xruns().snapshot();
    CHECK(x.startupXruns == 2);
    CHECK(x.interruptions == 1);
    CHECK(x.lateCallbacks == 1);
    CHECK(x.overloads == 0);
}

TEST_CASE("ws153 sim: BACKLINEDSP_SIM_FAULTS parses overload, late and driver faults", "[audio][sim][ws153]")
{
    const auto faults = parseSimulatedFaults("overload@300:6,late@4000:40,driver@8000,driver@9000:3");
    REQUIRE(faults.has_value());
    REQUIRE(faults->size() == 4);
    CHECK((*faults)[0].kind == SimulatedFault::Kind::Overload);
    CHECK((*faults)[0].atMs == 300);
    CHECK((*faults)[0].valueMs == 6);
    CHECK((*faults)[1].kind == SimulatedFault::Kind::Late);
    CHECK((*faults)[1].valueMs == 40);
    CHECK((*faults)[2].kind == SimulatedFault::Kind::Driver);
    CHECK((*faults)[2].valueMs == 1);
    CHECK((*faults)[3].valueMs == 3);
    CHECK(parseSimulatedFaults("")->empty());
    CHECK_FALSE(parseSimulatedFaults("crash@100").has_value());
    CHECK_FALSE(parseSimulatedFaults("late@100").has_value()); // un retraso de 0 ms no provoca nada
    CHECK_FALSE(parseSimulatedFaults("late@-5:10").has_value());
    CHECK_FALSE(parseSimulatedFaults("overload300:5").has_value());
}

TEST_CASE("ws153 sim: injected faults produce an overload, a late call and a driver cut in the simulated device",
          "[audio][sim][ws153]")
{
    SimulatedAudioOptions options;
    options.realtime = false; // el hilo del test hace de audio
    options.inputs = 2;
    options.outputs = 2;
    options.bufferSizes.push_back(2048);
    SimulatedAudioEngine sim(options);
    // 2048 muestras: periodo de 42,7 ms; el hueco empieza en 85 ms y el sleep del hilo del test nunca lo alcanza.
    REQUIRE(sim.open(AudioDeviceSetup{std::string(kSimulatedBackend),
                                      std::string(kSimulatedDevice),
                                      std::string(kSimulatedDevice),
                                      48000.0,
                                      2048,
                                      {},
                                      {}})
                .ok);
    // 2,1 s de cadencia estable (un bloque cada ~2 ms) para salir de la gracia.
    const auto steadyFor = [&](int ms)
    {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (std::chrono::steady_clock::now() < end)
        {
            sim.renderBlocks(1);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    };
    steadyFor(2'100);
    std::vector<XrunCut> cuts;
    sim.takeXrunCuts(cuts);
    cuts.clear();

    sim.injectFaults({{SimulatedFault::Kind::Overload, 0, 60}});
    steadyFor(400);
    sim.injectFaults({{SimulatedFault::Kind::Late, 0, 120}});
    steadyFor(400);
    sim.takeXrunCuts(cuts); // lee el driver antes del fallo
    const auto driverAt = steadyClockNs();
    sim.injectFaults({{SimulatedFault::Kind::Driver, 0, 2}});
    steadyFor(50);
    sim.takeXrunCuts(cuts); // incremento leído: pendiente
    steadyFor(400);
    sim.takeXrunCuts(cuts); // la ventana pasó: corte del driver

    const auto has = [&](XrunKind kind)
    { return std::any_of(cuts.begin(), cuts.end(), [&](const XrunCut& c) { return c.kind == kind; }); };
    for (const auto& c : cuts)
        UNSCOPED_INFO("corte " << static_cast<int>(c.kind) << " valor " << c.valueMs << " ms driver " << c.driverXruns
                               << " a " << c.msSinceStreamStart << " ms del arranque");
    // Lo provocado tiene que estar. Un corte natural del equipo (hueco de más de 85 ms) puede sumarse a los contadores,
    // así que éstos se comprueban con >=; lo determinista (los xruns del driver en bruto) va con igualdad.
    const auto ours = [&](XrunKind kind, double minMs)
    {
        return std::any_of(cuts.begin(), cuts.end(),
                           [&](const XrunCut& c) { return c.kind == kind && c.valueMs >= minMs; });
    };
    CHECK(ours(XrunKind::Overload, 60.0));
    CHECK(ours(XrunKind::Late, 120.0));
    const auto status = sim.status();
    CHECK(status.overloads >= 1);
    CHECK(status.lateCallbacks >= 1);
    CHECK(status.driverXruns == 2);
    CHECK(status.driverCuts <= 1);
    // El corte del driver sale solo salvo que un corte natural del callback cayera en su ventana (entonces se funde).
    const bool naturalNearDriver = std::any_of(cuts.begin(), cuts.end(),
                                               [&](const XrunCut& c)
                                               {
                                                   return c.source != XrunSource::Driver &&
                                                          c.monotonicNs > driverAt - 600 * kMs &&
                                                          c.monotonicNs < driverAt + 600 * kMs;
                                               });
    if (!naturalNearDriver)
    {
        CHECK(has(XrunKind::Driver));
        CHECK(status.driverCuts == 1);
    }
    CHECK(xrunTotal(status) == status.overloads + status.lateCallbacks + status.driverCuts);
    // resetCounters: a cero, también el del driver
    sim.resetCounters();
    const auto reset = sim.status();
    CHECK(reset.driverXruns == 0);
    CHECK(reset.driverCuts == 0);
    CHECK(xrunTotal(reset) == 0);
    sim.close();
}

// --- WS-153 (QA): bordes de la regla de fusión con el driver ---------------------------------------------------------

TEST_CASE("ws153 tracker: the 250 ms window is closed on both ends, before and after the read", "[audio][xruns][ws153]")
{
    const auto runCase = [](std::int64_t cutMs, std::int64_t cutNs, bool cutBeforeRead)
    {
        // Lectura con incremento en (1 000, 1 050] ms; ventana [750, 1 300] ms.
        XrunTracker tracker;
        tracker.restart(0, at(0));
        tracker.onDriverCount(0, at(1'000));
        EngineEvent e = gapEvent(cutMs, 40, XrunClass::Late);
        e.timeNs = cutMs * kMs + cutNs;
        if (cutBeforeRead)
            tracker.onEvent(e, at(1'040));
        tracker.onDriverCount(1, at(1'050));
        if (!cutBeforeRead)
            tracker.onEvent(e, at(1'310));
        tracker.settle(at(5'000));
        return tracker.driverCuts();
    };
    // Corte antes de la lectura: en el borde inferior se funde; 1 ns antes, no.
    CHECK(runCase(750, 0, true) == 0);
    CHECK(runCase(749, 999'999, true) == 1);
    // Corte después de la lectura (llega antes de que la ventana pase): en el borde superior se funde; 1 ns después,
    // no.
    CHECK(runCase(1'300, 0, false) == 0);
    CHECK(runCase(1'300, 1, false) == 1);
}

TEST_CASE("ws153 tracker: a pending driver read settles only once its window has strictly passed",
          "[audio][xruns][ws153]")
{
    XrunTracker tracker;
    tracker.restart(0, at(0));
    tracker.onDriverCount(0, at(1'000));
    tracker.onDriverCount(1, at(1'050));
    tracker.settle(at(1'300)); // justo en el borde: aún puede llegar un corte que lo funda
    CHECK(tracker.pendingDriverReads() == 1);
    CHECK(tracker.driverCuts() == 0);
    tracker.settle(XrunTracker::Now{1'300 * kMs + 1, kWallBase + 1'300});
    CHECK(tracker.pendingDriverReads() == 0);
    CHECK(tracker.driverCuts() == 1);
}

TEST_CASE("ws153 tracker: more than 16 cuts in the window never let a driver xrun count apart", "[audio][xruns][ws153]")
{
    XrunTracker tracker;
    tracker.restart(0, at(0));
    tracker.onDriverCount(0, at(1'000));
    // 40 cortes entre 800 y 1 039 ms (más que las 16 entradas de recent_), todos en la ventana de la lectura.
    for (int i = 0; i < 40; ++i)
        tracker.onEvent(gapEvent(800 + 6 * i, 40, XrunClass::Late), at(1'045));
    tracker.onDriverCount(3, at(1'050));
    tracker.settle(at(5'000));
    const auto cuts = takeAll(tracker);
    REQUIRE(cuts.size() == 40);
    CHECK(tracker.driverCuts() == 0);
    CHECK(cuts.back().driverXruns == 3); // anotado en el más reciente de la ventana

    // Y al revés: la lectura primero y 40 cortes después dentro de la ventana; el primero la funde.
    XrunTracker other;
    other.restart(0, at(0));
    other.onDriverCount(0, at(1'000));
    other.onDriverCount(2, at(1'050));
    for (int i = 0; i < 40; ++i)
        other.onEvent(gapEvent(1'060 + 5 * i, 40, XrunClass::Late), at(1'270));
    other.settle(at(5'000));
    CHECK(other.driverCuts() == 0);
    CHECK(takeAll(other).front().driverXruns == 2);
}

TEST_CASE("ws153 tracker: consecutive driver reads merge up to one second and the pending list has a cap",
          "[audio][xruns][ws153]")
{
    SECTION("exactly one second merges, one nanosecond more does not")
    {
        XrunTracker tracker;
        tracker.restart(0, at(0));
        tracker.onDriverCount(0, at(10'000));
        tracker.onDriverCount(1, at(10'100)); // pendiente (10 000, 10 100]
        tracker.onDriverCount(2, at(11'000)); // abarca justo 1 s desde 10 000: se une
        CHECK(tracker.pendingDriverReads() == 1);
        tracker.onDriverCount(3, XrunTracker::Now{11'000 * kMs + 1, kWallBase + 11'000}); // 1 s + 1 ns: aparte
        CHECK(tracker.pendingDriverReads() == 2);
        tracker.settle(at(20'000));
        CHECK(tracker.driverCuts() == 2);
        const auto cuts = takeAll(tracker);
        REQUIRE(cuts.size() == 2);
        CHECK(cuts[0].driverXruns == 2);
        CHECK(cuts[1].driverXruns == 1);
    }
    SECTION("with the cap reached the oldest read is classified at once and every cut keeps its own xruns")
    {
        XrunTracker tracker;
        tracker.restart(0, at(0));
        std::int64_t count = 0;
        tracker.onDriverCount(count, at(0));
        // Lecturas separadas 2 s (no se unen solas: abarcarían más de 1 s) y sin settle(): el tope retiene 32 y la más
        // antigua sale como corte propio al llegar otra.
        for (int i = 1; i <= 100; ++i)
            tracker.onDriverCount(++count, at(2'000 * i));
        CHECK(tracker.pendingDriverReads() == kXrunPendingDriverReadsMax);
        CHECK(tracker.driverCuts() == 100 - kXrunPendingDriverReadsMax); // las que salieron por el tope
        tracker.settle(at(1'000'000));
        const auto cuts = takeAll(tracker);
        REQUIRE(cuts.size() == 100);
        CHECK(tracker.driverCuts() == 100);
        // Atribución: cada corte lleva sólo su xrun y su propia hora; ninguno se lleva los de otros parones.
        for (std::size_t i = 0; i < cuts.size(); ++i)
        {
            INFO("corte " << i);
            CHECK(cuts[i].kind == XrunKind::Driver);
            CHECK(cuts[i].driverXruns == 1);
            CHECK(cuts[i].monotonicNs == 2'000 * static_cast<std::int64_t>(i + 1) * kMs);
        }
    }
}

TEST_CASE("ws153 tracker: a reset forgets pending driver reads and a negative count keeps the reference",
          "[audio][xruns][ws153]")
{
    XrunTracker tracker;
    tracker.restart(4, at(0));
    tracker.onDriverCount(6, at(1'000)); // +2 pendientes
    REQUIRE(tracker.pendingDriverReads() == 1);
    tracker.resetCounters(); // audio.resetXruns: lo pendiente pertenece a la medida anterior
    tracker.settle(at(5'000));
    CHECK(takeAll(tracker).empty());
    CHECK(tracker.driverCuts() == 0);

    tracker.onDriverCount(-1, at(6'000)); // el driver deja de informar: la referencia (6) no cambia
    tracker.onDriverCount(7, at(7'000));  // +1 desde 6, no +7
    tracker.settle(at(9'000));
    const auto cuts = takeAll(tracker);
    REQUIRE(cuts.size() == 1);
    CHECK(cuts[0].driverXruns == 1);
    CHECK(tracker.driverCuts() == 1);
}
