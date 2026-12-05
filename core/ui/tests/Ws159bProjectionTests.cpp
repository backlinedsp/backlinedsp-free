// WS-159 (fase b): lectura de la respuesta de `system.processes` y de `topProcesses` de `audio.xrunLog` con documentos
// escritos a mano (sin motor, sin red y sin leer jamás los procesos reales del equipo; los nombres son inventados).
// Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/rack/StateProjection.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace backlinedsp::ui;

TEST_CASE("ws159 projection: a full system.processes reply is read as the engine sends it",
          "[ws159][ws159b][projection]")
{
    const std::string json = R"({"supported":true,"warmingUp":false,"sort":"memory","intervalMs":2000,
      "sampledAtMs":123456,"wallTimeMs":1762978502354,"wallTime":"2026-11-12T21:15:02.354+01:00","cpuTotalPercent":41.0,
      "processes":[{"name":"programa-a.exe","pid":1234,"cpuPercent":28.4,"memoryMb":812.5,"self":false},
                   {"name":"workstage-prueba.exe","pid":77,"cpuPercent":12.0,"memoryMb":420.0,"self":true}]})";
    ProcessesSnapshot s;
    REQUIRE(parseProcessesReply(json, s));
    CHECK(s.loaded);
    CHECK(s.supported);
    CHECK_FALSE(s.warmingUp);
    CHECK(s.sort == ProcessSort::Memory);
    CHECK(s.intervalMs == 2000);
    CHECK(s.cpuTotalPercent == 41.0);
    CHECK(s.wallTime == "2026-11-12T21:15:02.354+01:00");
    REQUIRE(s.processes.size() == 2);
    CHECK(s.processes[0].name == "programa-a.exe");
    CHECK(s.processes[0].pid == 1234);
    CHECK(s.processes[0].cpuPercent == 28.4);
    CHECK(s.processes[0].memoryMb == 812.5);
    CHECK_FALSE(s.processes[0].self);
    CHECK(s.processes[1].self);
}

TEST_CASE("ws159 projection: warming up and unsupported replies carry nulls, never zeros or 1970",
          "[ws159][ws159b][projection]")
{
    ProcessesSnapshot s;
    REQUIRE(parseProcessesReply(R"({"supported":true,"warmingUp":true,"sort":"cpu","intervalMs":2000,"sampledAtMs":null,
        "wallTimeMs":null,"wallTime":null,"cpuTotalPercent":null,"processes":[]})",
                                s));
    CHECK(s.warmingUp);
    CHECK(s.cpuTotalPercent < 0.0); // null = no se sabe
    CHECK(s.wallTime.empty());
    CHECK(s.processes.empty());

    ProcessesSnapshot u;
    REQUIRE(parseProcessesReply(R"({"supported":false,"warmingUp":false,"sort":"cpu","intervalMs":2000,
        "sampledAtMs":null,"wallTimeMs":null,"wallTime":null,"cpuTotalPercent":null,"processes":[]})",
                                u));
    CHECK_FALSE(u.supported);
    CHECK_FALSE(u.warmingUp);
    CHECK(u.processes.empty());
    CHECK(u.cpuTotalPercent < 0.0);
}

TEST_CASE("ws159 projection: unreadable replies are refused and nameless processes skipped",
          "[ws159][ws159b][projection]")
{
    ProcessesSnapshot s;
    CHECK_FALSE(parseProcessesReply("", s));
    CHECK_FALSE(parseProcessesReply("no es json", s));
    CHECK_FALSE(parseProcessesReply("[]", s));
    CHECK_FALSE(parseProcessesReply(R"({"supported":true})", s)); // sin `processes`
    CHECK_FALSE(s.loaded);                                        // `out` no se toca si falla

    REQUIRE(parseProcessesReply(R"({"processes":[{"pid":1,"cpuPercent":5},{"name":"","pid":2},7,
        {"name":"programa-a.exe","pid":3,"cpuPercent":1.5,"memoryMb":10}]})",
                                s));
    REQUIRE(s.processes.size() == 1);
    CHECK(s.processes[0].name == "programa-a.exe");
    CHECK(s.supported); // por defecto, como el motor
    CHECK(s.sort == ProcessSort::Cpu);
}

TEST_CASE("ws159 projection: topProcesses of a cut in audio.xrunLog is read, absent means none",
          "[ws159][ws159b][projection]")
{
    CutsLogReply reply;
    REQUIRE(parseCutsLogReply(R"({"entries":[
        {"seq":3,"type":"cut","kind":"late","source":"gap","valueMs":41.6,"wallTime":"2026-11-12T21:15:02.354+01:00",
         "topProcesses":[{"name":"programa-a.exe","cpuPercent":28.4},{"name":"programa-b.exe","cpuPercent":19.0},
                         {"cpuPercent":3.0}]},
        {"seq":4,"type":"cut","kind":"overload","source":"callback","valueMs":9.0}],
        "lastSeq":4,"dropped":0,"droppedEvents":0,"capacity":200})",
                              reply));
    REQUIRE(reply.entries.size() == 2);
    REQUIRE(reply.entries[0].topProcesses.size() == 2); // la entrada sin nombre se salta
    CHECK(reply.entries[0].topProcesses[0].name == "programa-a.exe");
    CHECK(reply.entries[0].topProcesses[0].cpuPercent == 28.4);
    CHECK(reply.entries[1].topProcesses.empty());
}
