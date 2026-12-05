// WS-153 (fase c), D4: demostración de uso real. El motor real (audio simulado, sin dispositivo ni ventanas) recibe
// fallos programados con el mismo texto que `BACKLINEDSP_SIM_FAULTS` y la fuente de la UI (`ProtocolRackSource`) enseña
// lo que proyecta en cada paso: total, desglose, since, last, historial y, tras `audio.resetXruns`, el nuevo «desde» y
// la marca de reinicio. Imprime cada paso (se guarda en `08-funcionamiento.log`). Nombres de TEST_CASE solo ASCII.

#include "Ws060aSupport.h"
#include "backlinedsp/ui/rack/CutsModel.h"
#include "backlinedsp/ui/rack/StateProjection.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <iostream>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws060a;

TEST_CASE("ws153c demo: real engine with simulated faults, what the UI source projects before and after a reset",
          "[ws153c][protocol][sim][demo]")
{
    using namespace std::chrono_literals;
    const std::string schedule = "overload@0:60,late@700:60,driver@1400:2,late@2100:1500";
    const auto faults = audio_detail::parseSimulatedFaults(schedule); // el mismo intérprete que BACKLINEDSP_SIM_FAULTS
    REQUIRE(faults.has_value());
    std::cout << "\n== BACKLINEDSP_SIM_FAULTS=" << schedule << " (motor real, audio simulado)\n";

    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    const auto& io = rig.source.state().io;
    const auto dump = [&](const char* title)
    {
        const auto& c = io.cuts;
        std::cout << "-- " << title << "\n   barra: " << cuts::counterText(io.xruns) << " | known=" << c.known
                  << " total=" << c.total << " overload=" << c.overload << " late=" << c.late << " driver=" << c.driver
                  << " startup=" << c.startup << " interrupciones=" << c.interruptions << " lastSeq=" << c.lastSeq
                  << "\n";
        if (c.since)
            std::cout << "   " << cuts::sinceText(*c.since) << " (reason " << static_cast<int>(c.since->reason)
                      << ")\n";
        if (c.last)
            std::cout << "   " << cuts::lastText(*c.last, c.last->wallTimeMs + 1000, false) << " | "
                      << cuts::lastDetailText(*c.last, io.engineSampleRate) << "\n";
        std::cout << "   motor abierto: " << io.engineBufferSize << " muestras a " << io.engineSampleRate << " Hz\n";
    };
    dump("al abrir el audio");
    CHECK(io.cuts.total == 0);

    const auto deadline = std::chrono::steady_clock::now() + 2600ms; // pasa la ventana de gracia de 2 s del arranque
    while (std::chrono::steady_clock::now() < deadline)
        rig.pumpOnce();
    const auto startupBefore = io.cuts.startup;
    REQUIRE(rig.sim.load()->injectFaults(*faults) == faults->size());
    // Los tres fallos del callback (sobrecarga, llamada tardía e interrupción) salen siempre como cortes propios. Este
    // hilo hace de main del motor (pump() lee el contador del driver con el refresco del estado, cada 250 ms): mientras
    // llegan se mide el mayor hueco entre dos vueltas, que se usa abajo con el aviso del driver (WS-256).
    const auto callbackFaults = [&]
    { return io.cuts.overload >= 1 && io.cuts.late >= 1 && io.cuts.interruptions >= 1; };
    auto maxPumpGap = std::chrono::steady_clock::duration::zero();
    auto lastPump = std::chrono::steady_clock::now();
    const auto until = lastPump + 20s;
    while (!callbackFaults() && std::chrono::steady_clock::now() < until)
    {
        rig.pumpOnce();
        const auto now = std::chrono::steady_clock::now();
        maxPumpGap = std::max(maxPumpGap, now - lastPump);
        lastPump = now;
    }
    INFO("overload=" << io.cuts.overload << " late=" << io.cuts.late << " driver=" << io.cuts.driver
                     << " startup=" << io.cuts.startup << " interrupciones=" << io.cuts.interruptions);
    REQUIRE(callbackFaults());
    dump("tras provocar los cortes");
    CHECK(io.cuts.since->reason == SinceReason::Open);
    CHECK(io.cuts.last.has_value());
    CHECK(io.engineSampleRate > 0.0);
    CHECK(io.engineBufferSize > 0);

    // El aviso del driver (2 xruns a los 1400 ms) no siempre sale como corte propio (WS-256). XrunTracker funde un
    // incremento del driver con el corte del callback que caiga en la ventana de su lectura, ensanchada 250 ms por cada
    // lado (regla de deduplicación, XrunTracker.h), y con el equipo cargado eso pasa de dos maneras: el hilo simulado
    // llega tarde de verdad (cortes que nadie provocó), o main lee el contador tan espaciado que la ventana alcanza la
    // llamada tardía provocada (su corte es de los ~760 ms: hace falta una lectura de más de 390 ms, el refresco de
    // 250 ms más 140 ms de hueco de main). Fundido, `driver` se queda en 0 para siempre: esperar `driver >= 1` fallaba
    // a los 20 s. Lo determinista va con igualdad (los xruns en bruto que publica el motor) y el corte propio se exige
    // cuando no pudo pasar ninguna de las dos cosas.
    const bool onlyInjected =
        io.cuts.overload == 1 && io.cuts.late == 1 && io.cuts.interruptions == 1 && io.cuts.startup == startupBefore;
    const bool mainOnTime = maxPumpGap < 60ms; // margen sobre los 140 ms
    std::cout << "   aviso del driver: " << (io.cuts.driver == 1 ? "corte propio" : "fundido con un corte del callback")
              << " | mayor hueco de main " << std::chrono::duration_cast<std::chrono::milliseconds>(maxPumpGap).count()
              << " ms | " << (onlyInjected ? "solo los cortes provocados" : "con cortes que nadie provoco") << "\n";
    CHECK(rig.sim.load()->driverXrunCount() == 2);
    CHECK(rig.rawState().at("engine").at("audio").at("driverXruns") == 2);
    CHECK(io.cuts.driver <= 1);
    if (onlyInjected && mainOnTime)
        CHECK(io.cuts.driver == 1);

    REQUIRE(rig.source.requestXrunLog(0) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.cutsLog().loaded; }));
    std::cout << "-- historial (audio.xrunLog, mas reciente primero)\n";
    for (const auto& row :
         cuts::historyRows(rig.source.cutsLog().entries, cuts::HistoryFilter::All, false, io.engineSampleRate))
        std::cout << "   " << row.time << " | " << row.text << "\n";
    CHECK(rig.source.cutsLog().droppedEvents == 0);

    REQUIRE(rig.source.resetXruns() == CommandResult::Ok);
    // El motor publica `since` y los contadores en el mismo estado: al ver el «desde» del usuario, ya están a cero.
    REQUIRE(rig.waitFor([&] { return io.cuts.since.has_value() && io.cuts.since->reason == SinceReason::User; }));
    dump("tras audio.resetXruns");
    CHECK(io.cuts.total == 0);
    CHECK(io.cuts.overload == 0);
    CHECK(io.xruns == 0);
    REQUIRE(rig.source.requestXrunLog(cuts::nextSinceSeq(rig.source.cutsLog())) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.cutsLog().lastSeq >= io.cuts.lastSeq; }));
    std::cout << "-- historial desde el ultimo cero\n";
    for (const auto& row :
         cuts::historyRows(rig.source.cutsLog().entries, cuts::HistoryFilter::SinceReset, false, io.engineSampleRate))
        std::cout << "   " << row.time << " | " << row.text << "\n";
    std::cout << "-- el historial completo conserva " << rig.source.cutsLog().entries.size() << " sucesos\n";
    const auto& all = rig.source.cutsLog().entries;
    CHECK(std::any_of(all.begin(), all.end(),
                      [](const CutEntry& e) { return e.type == CutEntryType::Cut && e.kind == CutKind::Overload; }));
}
