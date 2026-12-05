// WS-159 (fase a): muestreador de procesos del sistema (monitor de rendimiento). Cálculo de % con muestras sintéticas,
// orden y recorte de `top`, arranque y parada del hilo por inactividad (tiempos cortos, con plazo), `warmingUp`, fuente
// no disponible, códec de `system.processes`, política de SHOW, `topProcesses` en los cortes (historial y AudioHost) y,
// en Windows, la fuente real (el propio proceso con `self: true` y memoria > 0) y el motor completo por protocolo.
// Sin ventanas ni dispositivos reales. Nombres de TEST_CASE en ASCII (ctest en Windows).

#include "../engine/Ws056Support.h"
#include "../protocol/Ws025Support.h"
#include "backlinedsp/protocol/Codec.h"
#include "engine/ShowMode.h"
#include "engine/XrunHistory.h"
#include "system/ProcessSampler.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using namespace backlinedsp;
using namespace backlinedsp::procmon;
using namespace std::chrono_literals;
using json = nlohmann::json;

namespace
{
RawProcess proc(std::uint32_t pid, const char* name, std::uint64_t cpuTicks, std::uint64_t memBytes = 0)
{
    RawProcess p;
    p.pid = pid;
    p.name = name;
    p.cpuTicks = cpuTicks;
    p.workingSetBytes = memBytes;
    p.createTime = 1000 + pid; // estable para el mismo pid
    return p;
}

constexpr std::uint64_t kMb = 1024 * 1024;

/// Fuente sintética: la lectura n-ésima suma 1000 ticks de máquina (400 en reposo) y los procesos A, B y C gastan 20 %,
/// 10 % y 5 % de ese tiempo. Cuenta las lecturas.
class FakeSource final : public ProcessSource
{
public:
    explicit FakeSource(bool isSupported = true) : supported_(isSupported)
    {
    }
    bool supported() const override
    {
        return supported_;
    }
    bool read(RawSample& out) override
    {
        const auto n = ++reads;
        out.totalTicks = n * 1000;
        out.idleTicks = n * 400;
        out.selfPid = 20;
        out.processes = {proc(10, "a.exe", n * 200, 100 * kMb), proc(20, "b.exe", n * 100, 50 * kMb),
                         proc(30, "c.exe", n * 50, 10 * kMb), proc(40, "d.exe", 0, 5 * kMb)};
        return true;
    }
    std::atomic<std::uint64_t> reads{0};

private:
    bool supported_;
};

/// Sampler con la fuente sintética, intervalo corto y parada a los 150 ms sin peticiones. Devuelve la fuente por
/// puntero (el sampler la posee y vive más que el test).
struct Rig
{
    explicit Rig(bool supported = true, std::chrono::milliseconds interval = 10ms,
                 std::chrono::milliseconds idleStop = 150ms)
    {
        auto owned = std::make_unique<FakeSource>(supported);
        source = owned.get();
        ProcessSamplerOptions options;
        options.interval = interval;
        options.idleStop = idleStop;
        options.lowPriority = false;
        options.clockMs = [] { return std::uint64_t{4242}; };
        options.wallClockMs = [] { return std::int64_t{1'762'978'443'120}; };
        sampler = std::make_unique<ProcessSampler>(std::move(owned), options);
    }
    FakeSource* source = nullptr;
    std::unique_ptr<ProcessSampler> sampler;
};

template <typename Predicate> bool waitFor(Predicate predicate, std::chrono::milliseconds timeout = 3s)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (predicate())
            return true;
        std::this_thread::sleep_for(2ms);
    }
    return predicate();
}
} // namespace

TEST_CASE("ws159 compute: cpu percent between two samples, order, self and edge cases", "[ws159][procmon]")
{
    RawSample before;
    before.totalTicks = 1000;
    before.idleTicks = 400;
    before.selfPid = 30;
    before.processes = {proc(1, "a.exe", 100), proc(2, "b.exe", 0), proc(5, "reused.exe", 10)};
    RawSample after;
    after.totalTicks = 2000;
    after.idleTicks = 900;
    after.selfPid = 30;
    after.processes = {proc(1, "a.exe", 300, 2 * kMb),               // +200 de 1000 = 20 %
                       proc(2, "b.exe", 100, 3 * kMb),               // 10 %
                       proc(3, "new.exe", 5000, 7 * kMb),            // sin lectura previa: 0 en esta muestra
                       proc(30, "Workstage-Free.exe", 0, 1 * kMb),   // propio por nombre y por pid
                       proc(31, "workstage-free.exe", 0, 1 * kMb),   // la otra mitad (interfaz o motor): también propio
                       proc(32, "BacklineDSP-Free.exe", 0, 1 * kMb), // WS-230 (b): el nombre nuevo también es propio
                       proc(5, "other.exe", 9999)};                  // mismo pid, otro nombre: otro proceso
    const auto s = computeSnapshot(before, after);
    REQUIRE(s.supported);
    REQUIRE_FALSE(s.warmingUp);
    CHECK(s.cpuTotalPercent == 50.0); // 1000 de tiempo, 500 en reposo
    REQUIRE(s.processes.size() == 7);
    CHECK(s.processes[0].name == "a.exe");
    CHECK(s.processes[0].cpuPercent == 20.0);
    CHECK(s.processes[0].memoryMb == 2.0);
    CHECK(s.processes[1].name == "b.exe");
    CHECK(s.processes[1].cpuPercent == 10.0);
    // Empate a 0 %: por memoria descendente, luego por pid.
    CHECK(s.processes[2].name == "new.exe");
    CHECK(s.processes[2].cpuPercent == 0.0);
    for (const auto& p : s.processes)
        CHECK(p.self == (p.pid == 30 || p.pid == 31 || p.pid == 32));

    // Sin avance del reloj de la máquina no hay base: sigue calentando.
    CHECK(computeSnapshot(after, after).warmingUp);
    // Un pid reutilizado (mismo pid y nombre, otra hora de creación) no hereda el tiempo de CPU del anterior.
    RawSample reused = after;
    reused.totalTicks = 3000;
    reused.idleTicks = 1400;
    reused.processes = {proc(1, "a.exe", 300 + 5000)};
    reused.processes[0].createTime += 777; // otro proceso con el mismo pid y nombre
    const auto afterReuse = computeSnapshot(after, reused);
    REQUIRE(afterReuse.processes.size() == 1);
    CHECK(afterReuse.processes[0].cpuPercent == 0.0);
    reused.processes[0].createTime = after.processes[0].createTime;         // el mismo proceso: sí cuenta
    CHECK(computeSnapshot(after, reused).processes[0].cpuPercent == 100.0); // +5000 de 1000: acotado a 100
    // Un contador de CPU que baja (proceso reiniciado con el mismo nombre y pid) cuenta 0, nunca negativo.
    RawSample reset = after;
    reset.totalTicks = 3000;
    reset.idleTicks = 1400;
    reset.processes = {proc(1, "a.exe", 10)};
    const auto afterReset = computeSnapshot(after, reset);
    REQUIRE(afterReset.processes.size() == 1);
    CHECK(afterReset.processes[0].cpuPercent == 0.0);
}

TEST_CASE("ws159 sampler: warming up first, then the list ordered and trimmed by top", "[ws159][procmon]")
{
    Rig rig;
    CHECK_FALSE(rig.sampler->running()); // sin peticiones no hay hilo
    CHECK(rig.source->reads == 0);

    const auto first = rig.sampler->request(15);
    CHECK(first.supported);
    CHECK(first.warmingUp);
    CHECK(first.processes.empty());
    REQUIRE(waitFor([&] { return rig.sampler->sampleCount() >= 2; }));

    const auto two = rig.sampler->request(2);
    REQUIRE_FALSE(two.warmingUp);
    REQUIRE(two.processes.size() == 2);
    CHECK(two.processes[0].name == "a.exe");
    CHECK(two.processes[0].cpuPercent == 20.0);
    CHECK(two.processes[1].name == "b.exe");
    CHECK(two.processes[1].self); // pid 20 = selfPid
    CHECK(two.cpuTotalPercent == 60.0);
    CHECK(two.sampledAtMs == 4242);
    CHECK(two.wallTimeMs == 1'762'978'443'120);
    CHECK(two.intervalMs == 10);

    CHECK(rig.sampler->request(1).processes.size() == 1);
    CHECK(rig.sampler->request(50).processes.size() == 4); // más de los que hay: todos

    // Por memoria el recorte también es por memoria: a.exe (100 MB), b.exe (50 MB), no los dos de más CPU por azar.
    const auto byMemory = rig.sampler->request(2, ProcessSort::Memory);
    REQUIRE(byMemory.processes.size() == 2);
    CHECK(byMemory.processes[0].name == "a.exe");
    CHECK(byMemory.processes[1].name == "b.exe");
    const auto byMemory3 = rig.sampler->request(3, ProcessSort::Memory);
    REQUIRE(byMemory3.processes.size() == 3);
    CHECK(byMemory3.processes[2].name == "c.exe"); // 10 MB; d.exe (5 MB) queda fuera aunque gaste 0 de CPU igual
    CHECK(rig.sampler->lastReadMicros() < 1'000'000);
}

TEST_CASE("ws159 sampler: the thread stops by itself without requests and restarts warming up", "[ws159][procmon]")
{
    Rig rig;
    rig.sampler->request(5);
    CHECK(rig.sampler->running());
    REQUIRE(waitFor([&] { return rig.sampler->sampleCount() >= 3; }));
    CHECK_FALSE(rig.sampler->request(5).warmingUp);
    CHECK(rig.sampler->peekTop(3).size() == 3);

    // Sin peticiones: el hilo termina (150 ms de inactividad) y deja de leer el sistema.
    REQUIRE(waitFor([&] { return !rig.sampler->running(); }));
    const auto readsAtStop = rig.source->reads.load();
    std::this_thread::sleep_for(60ms);
    CHECK(rig.source->reads == readsAtStop);
    CHECK(rig.sampler->peekTop(3).empty()); // parado: nada que acompañe a un corte

    // Una petición nueva lo arranca y la primera respuesta vuelve a calentar (la muestra vieja ya no vale).
    const auto again = rig.sampler->request(5);
    CHECK(again.warmingUp);
    CHECK(again.processes.empty());
    CHECK(rig.sampler->running());
    REQUIRE(waitFor([&] { return !rig.sampler->request(5).warmingUp; }));
}

TEST_CASE("ws159 sampler: peekTop is not a request and does not keep the thread alive", "[ws159][procmon]")
{
    Rig rig(true, 10ms, 120ms);
    rig.sampler->request(5);
    REQUIRE(waitFor([&] { return rig.sampler->sampleCount() >= 2; }));
    const auto top = rig.sampler->peekTop(2);
    REQUIRE(top.size() == 2);
    CHECK(top[0].first == "a.exe");
    CHECK(top[0].second == 20.0);
    const auto end = std::chrono::steady_clock::now() + 400ms;
    while (std::chrono::steady_clock::now() < end && rig.sampler->running())
    {
        rig.sampler->peekTop(3);
        std::this_thread::sleep_for(5ms);
    }
    CHECK_FALSE(rig.sampler->running());
}

TEST_CASE("ws159 sampler: an unsupported system answers supported false and never starts a thread", "[ws159][procmon]")
{
    Rig rig(false);
    const auto s = rig.sampler->request(15);
    CHECK_FALSE(s.supported);
    CHECK_FALSE(s.warmingUp);
    CHECK(s.processes.empty());
    CHECK_FALSE(rig.sampler->running());
    CHECK(rig.source->reads == 0);
    const auto j = processSnapshotJson(s);
    CHECK(j["supported"] == false);
    CHECK(j["warmingUp"] == false);
    CHECK(j["processes"].empty());
    CHECK(j["sampledAtMs"].is_null());
    CHECK(j["wallTimeMs"].is_null());
    CHECK(j["cpuTotalPercent"].is_null());
}

TEST_CASE("ws159 json: shape of the answer while warming up and with data", "[ws159][procmon]")
{
    ProcessSnapshot warming;
    warming.supported = true;
    warming.intervalMs = 2000;
    const auto w = processSnapshotJson(warming);
    CHECK(w["warmingUp"] == true);
    CHECK(w["sampledAtMs"].is_null());
    CHECK(w["cpuTotalPercent"].is_null());
    CHECK(w["intervalMs"] == 2000);
    CHECK(w["processes"].is_array());

    ProcessSnapshot s;
    s.supported = true;
    s.warmingUp = false;
    s.sampledAtMs = 99;
    s.wallTimeMs = 5;
    s.intervalMs = 2000;
    s.cpuTotalPercent = 41.04;
    s.processes = {ProcessInfo{"x.exe", 7, 12.345, 812.46, false}};
    const auto j = processSnapshotJson(s);
    CHECK(j["warmingUp"] == false);
    CHECK(j["cpuTotalPercent"] == 41.0);
    CHECK(j["sampledAtMs"] == 99);
    REQUIRE(j["processes"].size() == 1);
    const auto& p = j["processes"][0];
    CHECK(p["name"] == "x.exe");
    CHECK(p["pid"] == 7);
    CHECK(p["cpuPercent"] == 12.3);
    CHECK(p["memoryMb"] == 812.5);
    CHECK(p["self"] == false);
    CHECK(p.size() == 5); // nada de ruta ni línea de órdenes
}

TEST_CASE("ws159 codec: system.processes with top by default, clamped to 1-50, and SHOW allows it",
          "[ws159][protocol][codec]")
{
    const auto parse = [](const std::string& text)
    {
        ErrorInfo error;
        const auto parsed = parseClientMessage(text, error);
        REQUIRE(parsed.has_value());
        const auto* envelope = std::get_if<CommandEnvelope>(&*parsed);
        REQUIRE(envelope != nullptr);
        const auto* command = std::get_if<SystemProcesses>(&envelope->command);
        REQUIRE(command != nullptr);
        return *command;
    };
    CHECK(parse(R"({"type":"system.processes","id":1,"data":{}})").top == 15);
    CHECK(parse(R"({"type":"system.processes","id":1})").top == 15);
    CHECK(parse(R"({"type":"system.processes","id":1,"data":{"top":3}})").top == 3);
    CHECK(parse(R"({"type":"system.processes","id":1,"data":{"top":0}})").top == 1);
    CHECK(parse(R"({"type":"system.processes","id":1,"data":{"top":-4}})").top == 1);
    CHECK(parse(R"({"type":"system.processes","id":1,"data":{"top":500}})").top == 50);
    CHECK(parse(R"({"type":"system.processes","id":1,"data":{}})").sort == "cpu");
    CHECK(parse(R"({"type":"system.processes","id":1,"data":{"sort":"memory","top":4}})").sort == "memory");
    ErrorInfo sortError;
    CHECK_FALSE(
        parseClientMessage(R"({"type":"system.processes","id":1,"data":{"sort":"nombre"}})", sortError).has_value());
    ErrorInfo error;
    CHECK_FALSE(parseClientMessage(R"({"type":"system.processes","id":1,"data":{"top":"mucho"}})", error).has_value());

    CHECK_FALSE(isLockedByShowMode(SystemProcesses{}));
}

TEST_CASE("ws159 history: topProcesses appear in the cut entry only when present and never in the report",
          "[ws159][xruns]")
{
    XrunEntry e;
    e.kind = XrunEntryKind::Cut;
    e.cut.kind = XrunKind::Late;
    e.cut.source = XrunSource::Gap;
    e.wallTimeMs = 1'762'978'443'120;
    CHECK_FALSE(xrunEntryJson(e).contains("topProcesses")); // sin monitor activo, el campo no existe
    e.topProcesses = {{"a.exe", 31.5}, {"b.exe", 4.0}};
    const auto j = xrunEntryJson(e);
    REQUIRE(j.contains("topProcesses"));
    REQUIRE(j["topProcesses"].size() == 2);
    CHECK(j["topProcesses"][0]["name"] == "a.exe");
    CHECK(j["topProcesses"][0]["cpuPercent"] == 31.5);
    CHECK(j["topProcesses"][0].size() == 2);
    CHECK_FALSE(xrunEntryJson(e, false).contains("topProcesses")); // informe de diagnóstico y estado
}

TEST_CASE("ws159 host: a new cut takes the top processes in main when the sampler is active", "[ws159][host][xruns]")
{
    using namespace backlinedsp::ws056;
    RigOptions options;
    options.bufferSize = 2048;
    options.topProcesses = [] { return std::vector<std::pair<std::string, double>>{{"a.exe", 42.5}, {"b.exe", 3.0}}; };
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1})};
    rig.session.nextId = {2, 1, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.sim->injectFaults({{audio_detail::SimulatedFault::Kind::Overload, 0, 60}}) == 1);
    const auto end = std::chrono::steady_clock::now() + 600ms;
    while (std::chrono::steady_clock::now() < end)
    {
        rig.sim->renderBlocks(1);
        std::this_thread::sleep_for(2ms);
    }
    rig.tick(300);
    const auto entries = rig.host->xrunLog(0).entries;
    bool seen = false;
    for (const auto& entry : entries)
    {
        if (entry.kind == XrunEntryKind::Cut)
        {
            seen = true;
            REQUIRE(entry.topProcesses.size() == 2);
            CHECK(entry.topProcesses[0].first == "a.exe");
        }
        else
            CHECK(entry.topProcesses.empty()); // las marcas no llevan procesos
    }
    CHECK(seen);
}

namespace
{
/// Fija la fuente «no disponible» del motor mientras vive y la restaura.
struct UnsupportedSourceScope
{
    UnsupportedSourceScope()
    {
        setSystemProcessSourceForTests([] { return std::make_unique<FakeSource>(false); });
    }
    ~UnsupportedSourceScope()
    {
        setSystemProcessSourceForTests({});
    }
};
} // namespace

TEST_CASE("ws159 engine: an unsupported system answers supported false with null times, never 1970",
          "[ws159][engine][protocol]")
{
    using namespace backlinedsp::testing;
    UnsupportedSourceScope scope;
    TestEngine e(routingSession());
    for (int i = 0; i < 2; ++i) // también la segunda: nada arranca ni cambia
    {
        const auto result = e.call(SystemProcesses{5, "cpu"});
        REQUIRE(result.ok);
        const auto data = json::parse(result.data);
        CHECK(data["supported"] == false);
        CHECK(data["warmingUp"] == false);
        CHECK(data["processes"].is_array());
        CHECK(data["processes"].empty());
        CHECK(data["sampledAtMs"].is_null());
        CHECK(data["wallTimeMs"].is_null());
        CHECK(data["wallTime"].is_null());
        CHECK(data["cpuTotalPercent"].is_null());
        CHECK(data["sort"] == "cpu");
    }
}

#if defined(_WIN32)
#include "system/WindowsProcessInfo.h"

TEST_CASE("ws159 windows: the buffer walk never reads outside a truncated or corrupt buffer", "[ws159][procmon]")
{
    // Dos entradas seguidas con el nombre al final del búfer.
    constexpr std::size_t entrySize = sizeof(SystemProcessInformation);
    std::vector<unsigned char> buffer(entrySize * 2 + 64, 0);
    const auto namePos = entrySize * 2;
    const wchar_t name[] = L"abc.exe";
    std::memcpy(buffer.data() + namePos, name, sizeof(name) - sizeof(wchar_t));
    const auto entry = [&](std::size_t index)
    { return reinterpret_cast<SystemProcessInformation*>(buffer.data() + index * entrySize); };
    entry(0)->nextEntryOffset = static_cast<ULONG>(entrySize);
    entry(0)->uniqueProcessId = reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(10));
    entry(0)->imageName.length = sizeof(name) - sizeof(wchar_t);
    entry(0)->imageName.buffer = reinterpret_cast<PWSTR>(buffer.data() + namePos);
    entry(0)->createTime.QuadPart = 5;
    entry(0)->workingSetSize = 3 * kMb;
    entry(1)->uniqueProcessId = reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(11));
    entry(1)->imageName.length = 2000; // se sale del búfer: nombre vacío, no se lee
    entry(1)->imageName.buffer = reinterpret_cast<PWSTR>(buffer.data() + namePos);

    RawSample ok;
    CHECK(parseSystemProcessInformation(buffer.data(), buffer.size(), ok) == 2);
    REQUIRE(ok.processes.size() == 2);
    CHECK(ok.processes[0].name == "abc.exe");
    CHECK(ok.processes[0].pid == 10);
    CHECK(ok.processes[0].createTime == 5);
    CHECK(ok.processes[0].workingSetBytes == 3 * kMb);
    CHECK(ok.processes[1].name == "System"); // nombre fuera de rango

    // Búfer truncado en mitad de la segunda entrada: sólo se lee la primera.
    RawSample truncated;
    CHECK(parseSystemProcessInformation(buffer.data(), entrySize + 8, truncated) == 1);
    CHECK(truncated.processes.size() == 1);

    // Desplazamiento fuera de rango: se corta tras la entrada que lo trae.
    entry(0)->nextEntryOffset = 0x7FFFFFF0;
    RawSample wild;
    CHECK(parseSystemProcessInformation(buffer.data(), buffer.size(), wild) == 1);
    // Búfer más pequeño que una entrada o vacío: nada.
    RawSample none;
    CHECK(parseSystemProcessInformation(buffer.data(), entrySize - 1, none) == 0);
    CHECK(parseSystemProcessInformation(buffer.data(), 0, none) == 0);
    CHECK(none.processes.empty());
}

TEST_CASE("ws159 windows: the real source lists this process as self with memory and no paths", "[ws159][procmon]")
{
    auto source = createSystemProcessSource();
    REQUIRE(source->supported());
    RawSample a;
    RawSample b;
    REQUIRE(source->read(a));
    // Algo de CPU propia y de tiempo de pared entre las dos lecturas.
    const auto end = std::chrono::steady_clock::now() + 150ms;
    volatile std::uint64_t sink = 0;
    while (std::chrono::steady_clock::now() < end)
        sink = sink + 1;
    REQUIRE(source->read(b));
    CHECK(b.processes.size() > 10);
    CHECK(b.totalTicks > a.totalTicks);
    CHECK(b.idleTicks >= a.idleTicks);
    for (const auto& p : b.processes)
    {
        CHECK(p.pid != 0);
        CHECK_FALSE(p.name.empty());
        CHECK(p.name.find('\\') == std::string::npos); // sólo el nombre del ejecutable
        CHECK(p.name.find('/') == std::string::npos);
    }

    const auto snapshot = computeSnapshot(a, b);
    REQUIRE_FALSE(snapshot.warmingUp);
    CHECK(snapshot.cpuTotalPercent >= 0.0);
    CHECK(snapshot.cpuTotalPercent <= 100.0);
    const auto self = std::find_if(snapshot.processes.begin(), snapshot.processes.end(),
                                   [&](const ProcessInfo& p) { return p.pid == b.selfPid; });
    REQUIRE(self != snapshot.processes.end());
    CHECK(self->self);
    CHECK(self->memoryMb > 0.0);
    CHECK(self->cpuPercent >= 0.0);
}

TEST_CASE("ws159 engine: system.processes through the protocol, valid in SHOW, warming up and then the list",
          "[ws159][engine][protocol]")
{
    using namespace backlinedsp::testing;
    TestEngine e(routingSession());
    REQUIRE(e.call(ShowSet{true}).ok);

    const auto first = e.call(SystemProcesses{5});
    REQUIRE(first.ok);
    const auto firstData = json::parse(first.data);
    CHECK(firstData["supported"] == true);
    CHECK(firstData["warmingUp"] == true);
    CHECK(firstData["processes"].empty());
    CHECK(firstData["intervalMs"] == 2000);
    CHECK(firstData["wallTime"].is_null());

    json data;
    const auto deadline = std::chrono::steady_clock::now() + 8s;
    while (std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(300ms);
        const auto result = e.call(SystemProcesses{5});
        REQUIRE(result.ok);
        data = json::parse(result.data);
        if (data["warmingUp"] == false)
            break;
    }
    REQUIRE(data["warmingUp"] == false);
    CHECK(data["processes"].size() == 5);
    CHECK(data["cpuTotalPercent"].is_number());
    CHECK(data["wallTime"].is_string());
    CHECK(data["sampledAtMs"].is_number_unsigned());
    double last = 101.0;
    for (const auto& p : data["processes"])
    {
        CHECK(p["cpuPercent"].get<double>() <= last); // por CPU descendente
        last = p["cpuPercent"].get<double>();
    }
    CHECK(e.state().at("session").at("dirty") == false); // sólo lectura
    REQUIRE(e.call(ShowSet{false}).ok);
}

// Medida de coste (oculta: `backlinedsp-tests "[ws159-measure]"`; sale en 06-measure.log). Tiempo de una lectura
// completa del sistema, CPU del proceso con el muestreador a su ritmo real (2 s) durante 10 s y comprobación de que
// parado no queda hilo ni lecturas.
TEST_CASE("ws159 measure: cost of a full sample and nothing running when stopped", "[.][ws159-measure]")
{
    auto source = createSystemProcessSource();
    REQUIRE(source->supported());
    RawSample sample;
    std::vector<double> micros;
    for (int i = 0; i < 100; ++i)
    {
        const auto t0 = std::chrono::steady_clock::now();
        REQUIRE(source->read(sample));
        micros.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count());
    }
    std::sort(micros.begin(), micros.end());
    std::printf(
        "[ws159] lectura completa del sistema (%zu procesos), 100 lecturas: min %.0f us, mediana %.0f us, p95 %.0f us, "
        "max %.0f us\n",
        sample.processes.size(), micros.front(), micros[50], micros[95], micros.back());
    std::printf("[ws159] a un muestreo cada 2 s, la mediana equivale a %.4f %% de un nucleo\n",
                micros[50] / 2'000'000.0 * 100.0);

    ProcessSampler sampler(createSystemProcessSource()); // los valores reales: 2 s y parada a los 10 s
    const auto cpuMs = [&]
    {
        FILETIME created, exited, kernel, user;
        GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
        const auto ticks = [](const FILETIME& t)
        { return ((static_cast<std::uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 10'000.0; };
        return ticks(kernel) + ticks(user);
    };
    std::printf("[ws159] muestreador sin peticiones: running = %d, lecturas = %llu\n", sampler.running() ? 1 : 0,
                static_cast<unsigned long long>(sampler.sampleCount()));
    const double cpuBefore = cpuMs();
    const auto start = std::chrono::steady_clock::now();
    sampler.request(15);
    while (std::chrono::steady_clock::now() - start < 10s)
    {
        std::this_thread::sleep_for(500ms);
        sampler.request(15); // mantiene vivo el hilo
    }
    const double cpuUsed = cpuMs() - cpuBefore;
    const auto samples = sampler.sampleCount();
    std::printf("[ws159] 10 s activo: %llu muestras, ultima lectura %llu us, CPU del proceso de prueba %.1f ms en 10 s "
                "(%.3f %% de un nucleo; incluye el propio test)\n",
                static_cast<unsigned long long>(samples), static_cast<unsigned long long>(sampler.lastReadMicros()),
                cpuUsed, cpuUsed / 10'000.0 * 100.0);
    const auto stopRequestsAt = std::chrono::steady_clock::now();
    while (sampler.running() && std::chrono::steady_clock::now() - stopRequestsAt < 20s)
        std::this_thread::sleep_for(100ms);
    const auto stoppedAfter = std::chrono::duration<double>(std::chrono::steady_clock::now() - stopRequestsAt).count();
    const auto readsAtStop = sampler.sampleCount();
    std::this_thread::sleep_for(3s);
    std::printf(
        "[ws159] tras dejar de pedir: hilo parado a los %.1f s (running = %d); 3 s despues: %llu lecturas nuevas\n",
        stoppedAfter, sampler.running() ? 1 : 0, static_cast<unsigned long long>(sampler.sampleCount() - readsAtStop));
    CHECK_FALSE(sampler.running());
    CHECK(sampler.sampleCount() == readsAtStop);
}
#endif
