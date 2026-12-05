// WS-153 (fase c): lógica pura de la interfaz de los cortes de audio (CutsModel.h / CutsLogic.cpp), sin JUCE: rótulo y
// aspecto del contador, «hace N s», «desde las HH:MM», causa dominante, último corte, consejo causa x dispositivo (con
// la lista común que lee también el remoto), filas del historial y mezcla incremental de `audio.xrunLog`. Nombres de
// TEST_CASE solo ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/BarsLogic.h"
#include "backlinedsp/ui/rack/CutsModel.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <string>

using namespace backlinedsp::ui;
using namespace backlinedsp::ui::cuts;

namespace
{
const std::string kWall = "2026-11-12T21:07:44.123+01:00";

CutsSummary summary(std::uint64_t overload, std::uint64_t late, std::uint64_t driver)
{
    CutsSummary s;
    s.known = true;
    s.overload = overload;
    s.late = late;
    s.driver = driver;
    s.total = overload + late + driver;
    return s;
}

CutEntry cut(std::uint64_t seq, CutKind kind, std::int64_t wallMs, double valueMs = 23.0)
{
    CutEntry e;
    e.seq = seq;
    e.type = CutEntryType::Cut;
    e.kind = kind;
    e.source = kind == CutKind::Driver ? "driver" : "callback";
    e.valueMs = kind == CutKind::Driver ? 0.0 : valueMs;
    e.periodMs = 5.333;
    e.msSinceStreamStart = 220'000.0;
    e.atMs = wallMs;
    e.wallTimeMs = wallMs;
    e.wallTime = "2026-11-12T21:07:42.000+01:00";
    return e;
}

CutEntry mark(std::uint64_t seq, CutEntryType type)
{
    CutEntry e;
    e.seq = seq;
    e.type = type;
    e.wallTime = "2026-11-12T21:04:10.000+01:00";
    e.device = "Focusrite USB ASIO";
    e.backend = "ASIO";
    e.sampleRate = 48000.0;
    e.bufferSize = 128;
    return e;
}

AdviceContext context()
{
    AdviceContext c;
    c.bufferSize = 128;
    c.bufferSizes = {64, 128, 256, 512};
    c.sampleRate = 48000.0;
    return c;
}

std::string joined(const AdviceItem& item)
{
    std::string text = item.main;
    for (const auto& s : item.then)
        text += " " + s;
    return text;
}
} // namespace

TEST_CASE("ws153 ui bar: the counter says N cortes, never xrun, with the singular and the cap", "[ws153][ui][bar]")
{
    CHECK(counterText(0) == "0 cortes");
    CHECK(counterText(1) == "1 corte");
    CHECK(counterText(2) == "2 cortes");
    CHECK(counterText(3) == "3 cortes");
    CHECK(counterText(5'000'000) == "999999 cortes");
    CHECK(counterText(7).find("xrun") == std::string::npos);
    CHECK(counterAccessibleName(summary(0, 3, 0), false) == "3 cortes de audio. Abrir el panel de cortes");
    CHECK(counterAccessibleName(summary(1, 0, 0), true) == "1 corte de audio. Cerrar el panel de cortes");
}

TEST_CASE("ws153 ui bar: three looks, zero, old without fill and recent with fill at 60 s", "[ws153][ui][bar]")
{
    auto s = summary(0, 3, 0);
    s.last = cut(9, CutKind::Late, 1'000'000);
    CHECK(counterLook(summary(0, 0, 0), 1'000'000) == CounterLook::Zero);
    CHECK(counterLook(s, 1'000'000 + 59'000) == CounterLook::Recent); // 59 s
    CHECK(counterLook(s, 1'000'000 + 60'000) == CounterLook::Old);    // el borde: a los 60 s ya no hay relleno
    CHECK(counterLook(s, 1'000'000 + 61'000) == CounterLook::Old);
    CHECK(counterLook(s, 1'000'000 - 3'000) == CounterLook::Recent); // reloj algo adelantado: «ahora»
    // Motor anterior (sin `last`): nunca «reciente».
    auto legacy = summary(0, 0, 0);
    legacy.known = false;
    legacy.total = 4;
    CHECK(counterLook(legacy, 5) == CounterLook::Old);
    // Un corte de arranque o una interrupción no cuentan: no ponen el relleno.
    s.last = cut(9, CutKind::Startup, 1'000'000);
    CHECK(counterLook(s, 1'001'000) == CounterLook::Old);
    s.last = cut(9, CutKind::Interruption, 1'000'000);
    CHECK(counterLook(s, 1'001'000) == CounterLook::Old);
    CHECK_FALSE(countsInTotal(CutKind::Startup));
    CHECK(countsInTotal(CutKind::Driver));
}

TEST_CASE("ws153 ui time: ago, durations and the clock of the engine text", "[ws153][ui][time]")
{
    CHECK(agoText(12'000) == "hace 12 s");
    CHECK(agoText(59'999) == "hace 59 s");
    CHECK(agoText(60'000) == "hace 1 min");
    CHECK(agoText(4 * 60'000 + 5'000) == "hace 4 min");
    CHECK(agoText(3'599'000) == "hace 59 min");
    CHECK(agoText(3'600'000) == "hace 1 h");
    CHECK(agoText(2 * 3'600'000 + 59'000) == "hace 2 h");
    CHECK(agoText(-5'000) == "hace 0 s");
    CHECK(durationText(45'000) == "45 s");
    CHECK(durationText(220'000) == "3 min 40 s");
    CHECK(durationText(180'000) == "3 min");
    CHECK(durationText(2 * 3'600'000 + 5 * 60'000) == "2 h 5 min");
    CHECK(clockOf(kWall) == "21:07");
    CHECK(clockOf(kWall, true) == "21:07:44");
    CHECK(clockOf("21:04") == "21:04");
    CHECK(clockOf("nada").empty());
    CHECK(clockOf("2026-11-12T21:07").empty() == false);
}

TEST_CASE("ws153 ui summary: since by reason, empty state and the reset rule", "[ws153][ui][summary]")
{
    CutsSince since;
    since.wallTime = "2026-11-12T21:04:00.000+01:00";
    since.reason = SinceReason::Open;
    CHECK(sinceText(since) == "desde que se abrió el audio, a las 21:04");
    since.reason = SinceReason::User;
    CHECK(sinceText(since) == "desde que lo pusiste a cero, a las 21:04");
    since.reason = SinceReason::DeviceRestored;
    CHECK(sinceText(since) == "desde que volvió la tarjeta de sonido, a las 21:04");
    since.wallTime.clear();
    CHECK(sinceText(since) == "desde que volvió la tarjeta de sonido");
    since.wallTime = "2026-11-12T21:04:00.000+01:00";
    CHECK(emptyText(since) == "Sin cortes de audio desde las 21:04. Todo bien.");
    CHECK(emptyText(std::nullopt) == "Sin cortes de audio. Todo bien.");
    CHECK(resetDoneText("21:30") == "Contador a cero · 21:30");
    CHECK(resetDoneText("") == "Contador a cero");

    auto s = summary(0, 1, 0);
    CHECK(resetEnabled(s));
    s = summary(0, 0, 0);
    CHECK(resetEnabled(s)); // a cero desde que se abrió el audio: se puede reiniciar
    s.since = CutsSince{0, 0, "", SinceReason::User};
    CHECK_FALSE(resetEnabled(s)); // ya se puso a cero y no hay nada nuevo
    CutsSummary legacy;
    legacy.total = 4;
    CHECK(resetEnabled(legacy));
    legacy.total = 0;
    CHECK_FALSE(resetEnabled(legacy));
}

TEST_CASE("ws153 ui causes: dominant cause with ties, ranking and the plain sentences", "[ws153][ui][causes]")
{
    CHECK_FALSE(dominantCause(summary(0, 0, 0)).has_value());
    CHECK(*dominantCause(summary(2, 2, 1)) == Cause::Overload); // empate: gana overload
    CHECK(*dominantCause(summary(1, 2, 2)) == Cause::Late);     // y luego late
    CHECK(*dominantCause(summary(0, 1, 3)) == Cause::Driver);
    const auto ranked = rankedCauses(summary(1, 3, 3));
    CHECK(ranked == std::vector<Cause>{Cause::Late, Cause::Driver, Cause::Overload});
    CHECK(causeName(Cause::Overload, false) == "El equipo tardó en procesar");
    CHECK(causeName(Cause::Late, false) == "Windows llamó tarde al audio");
    CHECK(causeName(Cause::Late, true) == "El sistema llamó tarde al audio");
    CHECK(causeName(Cause::Driver, false) == "La tarjeta o su driver avisó de un corte");
    for (const auto c : {Cause::Overload, Cause::Late, Cause::Driver})
    {
        CHECK(causeSentence(c, false).size() > 40);
        CHECK(causeSentence(c, false).find("xrun") == std::string::npos);
    }
    CHECK(isMacBackend("CoreAudio"));
    CHECK_FALSE(isMacBackend("Windows Audio"));
}

TEST_CASE("ws153 ui last cut: time, cause and ms; no ms for the driver; not counted marks", "[ws153][ui][last]")
{
    const auto late = cut(7, CutKind::Late, 1'000'000, 23.0);
    CHECK(lastText(late, 1'012'000, false) == "Último: hace 12 s · Windows llamó tarde · 23 ms");
    CHECK(lastText(late, 1'012'000, true) == "Último: hace 12 s · El sistema llamó tarde · 23 ms");
    CHECK(lastText(cut(7, CutKind::Driver, 1'000'000), 1'000'000 + 4 * 60'000, false) ==
          "Último: hace 4 min · La tarjeta avisó de un corte");
    CHECK(lastText(cut(7, CutKind::Overload, 1'000'000, 31.5), 1'001'000, false) ==
          "Último: hace 1 s · El equipo tardó en procesar · 31,5 ms");
    CHECK(lastText(cut(7, CutKind::Startup, 1'000'000), 1'001'000, false) ==
          "Último: hace 1 s · Al arrancar el audio · 23 ms (no cuenta)");
    CHECK(lastText(cut(7, CutKind::Interruption, 1'000'000, 8000.0), 1'001'000, false) ==
          "Último: hace 1 s · Parón del sistema · 8000 ms (no cuenta)");
    CHECK(lastDetailText(late) == "Con un búfer de 5,3 ms; llevaba 3 min 40 s con el audio en marcha.");
    // D2: con la tasa del motor, el búfer del momento del corte en muestras y ms del mismo origen.
    CHECK(lastDetailText(late, 48000.0) ==
          "Con un búfer de 256 muestras (5,3 ms); llevaba 3 min 40 s con el audio en marcha.");
    auto unknown = late;
    unknown.msSinceStreamStart = -1.0;
    CHECK(lastDetailText(unknown) == "Con un búfer de 5,3 ms.");
    unknown.periodMs = 0.0;
    CHECK(lastDetailText(unknown).empty());
}

TEST_CASE("ws153 ui advice: the backend kind comes from the backend name", "[ws153][ui][advice]")
{
    CHECK(backendKindOf("Windows Audio") == BackendKind::WindowsShared);
    CHECK(backendKindOf("Windows Audio (Exclusive Mode)") == BackendKind::WindowsExclusive);
    CHECK(backendKindOf("Windows Audio (Low Latency Mode)") == BackendKind::WindowsExclusive);
    CHECK(backendKindOf("ASIO") == BackendKind::Asio);
    CHECK(backendKindOf("DirectSound") == BackendKind::DirectSound);
    CHECK(backendKindOf("CoreAudio") == BackendKind::CoreAudio);
    CHECK(backendKindOf("Simulated") == BackendKind::Unknown);
    CHECK(backendKindOf("") == BackendKind::Unknown);
    CHECK(backendKindName(BackendKind::WindowsShared) == "Windows Audio");
}

TEST_CASE("ws153 ui advice: nothing without cuts, observe with fewer than three", "[ws153][ui][advice]")
{
    const auto none = adviceFor(summary(0, 0, 0), BackendKind::Asio, context());
    CHECK(none.mode == Advice::Mode::Nothing);
    CHECK(none.text == "No hace falta tocar nada.");
    const auto few = adviceFor(summary(1, 1, 0), BackendKind::Asio, context());
    CHECK(few.mode == Advice::Mode::Observe);
    CHECK(few.text == "Con tan pocos cortes puede ser casual. Pon a cero y sigue observando antes de cambiar nada.");
    CHECK(few.items.empty());
    CHECK(adviceFor(summary(3, 0, 0), BackendKind::Asio, context()).mode == Advice::Mode::Causes); // con 3 ya aconseja
}

TEST_CASE("ws153 ui advice: every cause on every backend, and never raise the buffer on shared Windows Audio",
          "[ws153][ui][advice]")
{
    int combinations = 0;
    for (const auto backend : {BackendKind::WindowsShared, BackendKind::WindowsExclusive, BackendKind::Asio,
                               BackendKind::DirectSound, BackendKind::CoreAudio, BackendKind::Unknown})
        for (const auto cause : {Cause::Overload, Cause::Late, Cause::Driver})
        {
            const auto s = cause == Cause::Overload ? summary(5, 0, 0)
                           : cause == Cause::Late   ? summary(0, 5, 0)
                                                    : summary(0, 0, 5);
            const auto advice = adviceFor(s, backend, context());
            INFO(backendKindName(backend) << " / " << causeName(cause, false));
            REQUIRE(advice.mode == Advice::Mode::Causes);
            REQUIRE(advice.items.size() == 1);
            CHECK(advice.items[0].cause == cause);
            CHECK(advice.items[0].main.size() > 10);
            CHECK(advice.items[0].then.size() >= 1);
            CHECK(advice.items[0].then.size() <= 2);
            if (backend == BackendKind::WindowsShared)
            {
                auto text = joined(advice.items[0]);
                std::transform(text.begin(), text.end(), text.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                CHECK(text.find("sube el búfer") == std::string::npos);
                CHECK(text.find("subir el búfer") == std::string::npos);
                CHECK_FALSE(advice.pointsToDevice);
            }
            ++combinations;
        }
    CHECK(combinations == 18);
}

TEST_CASE("ws153 ui advice: the buffer step carries its latency, and SHOW says it cannot be changed now",
          "[ws153][ui][advice]")
{
    CHECK(bufferStepText(context()) ==
          "Sube el búfer un escalón en Canales › Dispositivo (de 128 a 256 muestras; de 2,7 ms a 5,3 ms de latencia).");
    auto noSizes = context();
    noSizes.bufferSizes.clear();
    CHECK(bufferStepText(noSizes) == "Sube el búfer un escalón en Canales › Dispositivo.");
    auto biggest = context();
    biggest.bufferSize = 512;
    CHECK(bufferStepText(biggest) == "Sube el búfer un escalón en Canales › Dispositivo.");

    auto show = context();
    show.showMode = true;
    const auto advice = adviceFor(summary(5, 0, 0), BackendKind::Asio, show);
    CHECK(advice.items[0].main.find("Con SHOW activo no puedes cambiarlo; hazlo en el descanso.") != std::string::npos);
    CHECK(advice.pointsToDevice);
    // El paso que no se hace en BacklineDSP (cable, driver) no lleva la frase de SHOW.
    const auto driver = adviceFor(summary(0, 0, 5), BackendKind::WindowsShared, show);
    CHECK(joined(driver.items[0]).find("SHOW") == std::string::npos);
}

TEST_CASE("ws153 ui advice: below 60 percent the next cause is added", "[ws153][ui][advice]")
{
    const auto mixed = adviceFor(summary(3, 2, 1), BackendKind::WindowsExclusive, context());
    REQUIRE(mixed.items.size() == 2);
    CHECK(mixed.items[0].cause == Cause::Overload);
    CHECK(mixed.items[1].cause == Cause::Late);
    CHECK(adviceFor(summary(3, 2, 0), BackendKind::WindowsExclusive, context()).items.size() == 1); // justo el 60 %
    CHECK(adviceFor(summary(8, 1, 0), BackendKind::WindowsExclusive, context()).items.size() == 1);
    const auto tie = adviceFor(summary(2, 2, 1), BackendKind::Asio, context()); // 40 %: empate -> overload y late
    REQUIRE(tie.items.size() == 2);
    CHECK(tie.items[0].cause == Cause::Overload);
    CHECK(tie.items[1].cause == Cause::Late);
}

TEST_CASE("ws153 ui advice: the common advice list agrees with the remote (parity fixture)",
          "[ws153][ui][advice][parity]")
{
    std::ifstream in(BACKLINEDSP_CUTS_PARITY_FIXTURE, std::ios::binary);
    REQUIRE(in.good());
    const auto doc = nlohmann::json::parse(in);
    const auto causeOf = [](const std::string& name)
    { return name == "overload" ? Cause::Overload : (name == "late" ? Cause::Late : Cause::Driver); };
    int checked = 0;
    for (const auto& c : doc.at("cases"))
    {
        const auto name = c.at("name").get<std::string>();
        INFO(name);
        CutsSummary s;
        s.known = true;
        s.overload = c.at("counts").at("overload").get<std::uint64_t>();
        s.late = c.at("counts").at("late").get<std::uint64_t>();
        s.driver = c.at("counts").at("driver").get<std::uint64_t>();
        s.total = s.overload + s.late + s.driver;
        AdviceContext ctx;
        ctx.showMode = c.at("showMode").get<bool>();
        ctx.bufferSize = c.at("bufferSize").get<int>();
        ctx.bufferSizes = c.at("bufferSizes").get<std::vector<int>>();
        ctx.sampleRate = c.at("sampleRate").get<double>();
        const auto advice = adviceFor(s, backendKindOf(c.at("backend").get<std::string>()), ctx);
        const auto& expect = c.at("expect");
        const auto mode = expect.at("mode").get<std::string>();
        CHECK(advice.mode == (mode == "nothing"   ? Advice::Mode::Nothing
                              : mode == "observe" ? Advice::Mode::Observe
                                                  : Advice::Mode::Causes));
        CHECK(advice.text == expect.at("text").get<std::string>());
        CHECK(advice.pointsToDevice == expect.at("pointsToDevice").get<bool>());
        const auto& items = expect.at("items");
        REQUIRE(advice.items.size() == items.size());
        for (std::size_t i = 0; i < items.size(); ++i)
        {
            CHECK(advice.items[i].cause == causeOf(items[i].at("cause").get<std::string>()));
            CHECK(advice.items[i].main == items[i].at("main").get<std::string>());
            CHECK(advice.items[i].then == items[i].at("then").get<std::vector<std::string>>());
        }
        ++checked;
    }
    CHECK(checked >= 20);
}

TEST_CASE("ws153 ui history: rows newest first with time, class and duration, and the marks", "[ws153][ui][history]")
{
    std::vector<CutEntry> entries;
    entries.push_back(mark(1, CutEntryType::DeviceOpened));
    entries.push_back(cut(2, CutKind::Startup, 1'000));
    entries.push_back(cut(3, CutKind::Late, 2'000, 23.0));
    auto lost = mark(4, CutEntryType::DeviceLost);
    lost.reason = "el driver desapareció";
    entries.push_back(lost);
    entries.push_back(mark(5, CutEntryType::DeviceRestored));
    entries.push_back(cut(6, CutKind::Driver, 3'000));
    entries.back().driverXruns = 3;
    entries.push_back(mark(7, CutEntryType::Reset));
    entries.push_back(cut(8, CutKind::Overload, 4'000, 31.0));
    entries.push_back(cut(9, CutKind::Interruption, 5'000, 4000.0));

    const auto all = historyRows(entries, HistoryFilter::All, false);
    REQUIRE(all.size() == 9);
    CHECK(all.front().seq == 9); // la más reciente primero
    CHECK(all.back().seq == 1);
    CHECK(all[0].text == "Parón del sistema · 4000 ms (no cuenta)");
    CHECK(all[0].style == HistoryRow::Style::NoCount);
    CHECK(all[1].text == "El equipo tardó en procesar · 31 ms");
    CHECK(all[1].style == HistoryRow::Style::Cut);
    CHECK(all[1].time == "21:07:42");
    CHECK(all[2].text == "Contador puesto a cero");
    CHECK(all[2].style == HistoryRow::Style::Mark);
    CHECK(all[3].text == "La tarjeta avisó de un corte · 3 avisos");
    CHECK(all[4].text == "Volvió «Focusrite USB ASIO»; contador a cero");
    CHECK(all[5].text == "Se perdió «Focusrite USB ASIO» (el driver desapareció)");
    CHECK(all[6].text == "Windows llamó tarde · 23 ms");
    CHECK(all[7].text == "Al arrancar el audio · 23 ms (no cuenta)");
    CHECK(all[8].text == "Se abrió «Focusrite USB ASIO» · 48 kHz · búfer 128");
    CHECK(all[8].time == "21:04:10");

    // Por defecto: desde el último cero (la marca incluida).
    const auto since = historyRows(entries, HistoryFilter::SinceReset, false);
    REQUIRE(since.size() == 3);
    CHECK(since.back().seq == 7);
    // Solo cortes: sin marcas, pero con los que no cuentan.
    const auto onlyCuts = historyRows(entries, HistoryFilter::CutsOnly, false);
    REQUIRE(onlyCuts.size() == 5);
    CHECK(std::all_of(onlyCuts.begin(), onlyCuts.end(),
                      [](const HistoryRow& r) { return r.style != HistoryRow::Style::Mark; }));
    // macOS: «El sistema llamó tarde».
    CHECK(historyRows({cut(1, CutKind::Late, 0)}, HistoryFilter::All, true)[0].text ==
          "El sistema llamó tarde · 23 ms");
    CHECK(historyRows({}, HistoryFilter::All, false).empty());
    // Sin marcas de reinicio, «desde el último cero» enseña todo.
    CHECK(historyRows({cut(1, CutKind::Late, 0), cut(2, CutKind::Late, 0)}, HistoryFilter::SinceReset, false).size() ==
          2);
    // El detalle de un corte: periodo, tiempo desde el arranque y avisos del driver.
    auto detailed = cut(3, CutKind::Late, 0);
    detailed.driverXruns = 2;
    CHECK(historyRows({detailed}, HistoryFilter::All, false)[0].detail ==
          "Con un búfer de 5,3 ms; llevaba 3 min 40 s con el audio en marcha. La tarjeta también avisó (2).");
}

TEST_CASE("ws153 ui history: the log merges incrementally without duplicates and follows lastSeq", "[ws153][ui][log]")
{
    CutsLog log;
    CutsSummary s = summary(0, 3, 0);
    s.lastSeq = 3;
    CHECK(logStale(s, log)); // nunca se pidió
    CHECK(nextSinceSeq(log) == 0);

    CutsLogReply first;
    first.entries = {mark(1, CutEntryType::DeviceOpened), cut(2, CutKind::Late, 100), cut(3, CutKind::Late, 200)};
    first.lastSeq = 3;
    first.capacity = 200;
    mergeLog(log, first);
    CHECK(log.loaded);
    CHECK(log.ok);
    CHECK(log.entries.size() == 3);
    CHECK(log.lastSeq == 3);
    CHECK(log.seq == 1);
    CHECK_FALSE(logStale(s, log));
    CHECK(nextSinceSeq(log) == 3);

    // Llegan dos nuevas; el motor repite una ya vista: no se duplica.
    CutsLogReply second;
    second.entries = {cut(3, CutKind::Late, 200), cut(4, CutKind::Overload, 300), cut(5, CutKind::Driver, 400)};
    second.lastSeq = 5;
    mergeLog(log, second);
    REQUIRE(log.entries.size() == 5);
    CHECK(log.entries[3].seq == 4);
    CHECK(log.lastSeq == 5);
    s.lastSeq = 5;
    CHECK_FALSE(logStale(s, log));
    s.lastSeq = 6;
    CHECK(logStale(s, log)); // cambió `lastSeq`: hay que pedir
    CHECK(nextSinceSeq(log) == 5);

    // `dropped` se actualiza y `droppedEvents` nunca baja.
    CutsLogReply lossy;
    lossy.lastSeq = 5;
    lossy.dropped = 7;
    lossy.droppedEvents = 3;
    mergeLog(log, lossy);
    CHECK(log.dropped == 7);
    CHECK(log.droppedEvents == 3);
    CutsLogReply fewer;
    fewer.lastSeq = 5;
    fewer.droppedEvents = 1;
    mergeLog(log, fewer);
    CHECK(log.droppedEvents == 3);

    // Un fallo marca el error pero conserva lo cargado.
    failLog(log, "");
    CHECK_FALSE(log.ok);
    CHECK(log.error == "No se pudo leer el historial.");
    CHECK(log.entries.size() == 5);
    mergeLog(log, fewer);
    CHECK(log.ok);
    CHECK(log.error.empty());
}

TEST_CASE("ws153 ui history: the capacity caps the rows and an engine restart reloads from zero", "[ws153][ui][log]")
{
    CutsLog log;
    CutsLogReply big;
    big.capacity = 4;
    for (std::uint64_t i = 1; i <= 6; ++i)
        big.entries.push_back(cut(i, CutKind::Late, static_cast<std::int64_t>(i)));
    big.lastSeq = 6;
    mergeLog(log, big);
    REQUIRE(log.entries.size() == 4);
    CHECK(log.entries.front().seq == 3); // las más antiguas salen

    // El motor se reinició: su `seq` vuelve a empezar. Lo guardado ya no vale y se pide desde cero.
    CutsLogReply restarted;
    restarted.lastSeq = 1;
    restarted.entries = {mark(1, CutEntryType::DeviceOpened)};
    mergeLog(log, restarted);
    CHECK(log.entries.empty());
    CHECK_FALSE(log.loaded);
    CHECK(nextSinceSeq(log) == 0);
    CutsSummary s = summary(0, 0, 0);
    s.lastSeq = 1;
    CHECK(logStale(s, log));
    mergeLog(log, restarted);
    CHECK(log.entries.size() == 1);
    CHECK(log.loaded);
}

TEST_CASE("ws153 ui copy: the summary text for a chat names the counts and the device", "[ws153][ui][summary]")
{
    auto s = summary(1, 2, 0);
    s.startup = 1;
    s.since = CutsSince{0, 0, "2026-11-12T21:04:00.000+01:00", SinceReason::User};
    s.last = cut(5, CutKind::Late, 1'000'000, 23.0);
    const auto text = summaryText(s, "ASIO", 1'012'000);
    CHECK(text.find("Cortes de audio: 3 (desde que lo pusiste a cero, a las 21:04)") != std::string::npos);
    CHECK(text.find("- El equipo tardó en procesar: 1") != std::string::npos);
    CHECK(text.find("- Windows llamó tarde al audio: 2") != std::string::npos);
    CHECK(text.find("No cuentan: 1 al arrancar, 0 parones del sistema") != std::string::npos);
    CHECK(text.find("Último: hace 12 s") != std::string::npos);
    CHECK(text.find("Dispositivo: ASIO") != std::string::npos);
    CutsSummary legacy;
    legacy.total = 5;
    CHECK(summaryText(legacy, "", 0).find("Este motor no distingue la causa") != std::string::npos);
}

TEST_CASE("ws153 ui history: the detail says the buffer in samples and ms with the engine rate", "[ws153][ui][history]")
{
    const auto rows = historyRows({cut(3, CutKind::Late, 0)}, HistoryFilter::All, false, 48000.0);
    REQUIRE(rows.size() == 1);
    CHECK(rows[0].detail == "Con un búfer de 256 muestras (5,3 ms); llevaba 3 min 40 s con el audio en marcha.");
}

TEST_CASE("ws153 ui advice: an unknown device is sent to Dispositivo and never told to raise the buffer",
          "[ws153][ui][advice]")
{
    const auto advice = adviceFor(summary(5, 0, 0), BackendKind::Unknown, context());
    REQUIRE(advice.items.size() == 1);
    CHECK(joined(advice.items[0]).find("búfer") == std::string::npos);
    CHECK(advice.items[0].then == std::vector<std::string>{"Revisa el dispositivo en Canales › Dispositivo."});
    CHECK(advice.pointsToDevice);
}

TEST_CASE("ws153 ui bar plan: with cuts the counter is the last thing to leave the status block", "[ws153][ui][bar]")
{
    TopBarMeasure m;
    m.gap = 8;
    m.ctl = 44;
    m.brandW = 90;
    m.nameW = 120;
    m.minNameW = 60;
    m.snapNameW = 120;
    m.snapNumW = 20;
    m.nextW = 100;
    m.statusW = 300;
    m.showW = 96;
    m.panicW = 132;
    int counterOnlySeen = 0;
    int statusSeen = 0;
    for (int width = 360; width <= 1400; width += 4)
    {
        m.width = width;
        m.counterW = 100;
        const auto withCuts = planTopBar(m);
        m.counterW = 0;
        const auto zero = planTopBar(m);
        INFO("ancho " << width);
        // Con 0 cortes el contador puede irse con el estado; con cortes sólo se va tras kHz, búfer y CPU.
        CHECK_FALSE(zero.counterOnly);
        CHECK_FALSE((withCuts.showStatus && withCuts.counterOnly));
        if (withCuts.showStatus)
            ++statusSeen;
        if (withCuts.counterOnly)
        {
            ++counterOnlySeen;
            CHECK(withCuts.status.width == 100);
            if (withCuts.fits)
            {
                // WS-253 (a): en el último recurso (`TightGaps`) el hueco hasta SHOW es uno, no dos (y medio con
                // `TighterGaps`, ronda 4).
                const int seam = withCuts.level == TopBarLevel::TighterGaps ? std::max(2, m.gap / 2)
                                 : withCuts.level == TopBarLevel::TightGaps ? m.gap
                                                                            : 2 * m.gap;
                CHECK(withCuts.status.x + withCuts.status.width + seam <= withCuts.show.x);
            }
        }
        // Dar sitio al contador no recorta nada más que el estado (el título y el cue se mantienen o se recortan igual
        // que sin contador, sólo con un nivel de diferencia como mucho por su ancho).
        CHECK(static_cast<int>(withCuts.level) >= static_cast<int>(zero.level));
    }
    CHECK(statusSeen > 0);
    CHECK(counterOnlySeen > 0);
}
