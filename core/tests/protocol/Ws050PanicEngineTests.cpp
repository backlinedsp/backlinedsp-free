// WS-050 (a): botón de pánico a través del motor real (procesador nulo, sin audio): `panic.set` publica
// `engine.panic {on, since}` y los avisos `panic.on`/`panic.off`, no ensucia la sesión, vale en modo SHOW, un
// `snapshot.recall` no lo quita, `pong.clockMs` da el reloj de `since` y el binding MIDI (inyectado por la bandeja)
// actúa en SHOW: Note momentáneo, PC alterna. Con WS_CLI_DEMO_LOG_WS050=<archivo>, además, una sesión de ejemplo de
// `backlinedsp-cli panic` contra el motor (evidencia 04-cli-a.log). Sin dispositivos reales. Nombres ASCII.

#include "Ws025Support.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <thread>
#if !defined(_WIN32)
#include <sys/wait.h>
#endif

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace std::chrono_literals;

namespace
{
ControlAction panicAction()
{
    ControlAction action;
    action.kind = ControlActionKind::Panic;
    return action;
}

/// ¿Llegó (en `seen` o en el siguiente segundo) un aviso con `code`? Devuelve su nivel.
std::optional<NoticeLevel> findNotice(TestEngine& e, std::vector<ServerMessage>& seen, const std::string& code)
{
    const auto deadline = std::chrono::steady_clock::now() + 1s;
    std::size_t checked = 0;
    while (true)
    {
        for (; checked < seen.size(); ++checked)
            if (const auto* notice = std::get_if<Notice>(&seen[checked]); notice && notice->code == code)
                return notice->level;
        if (std::chrono::steady_clock::now() >= deadline)
            return std::nullopt;
        if (auto message = e.client.receive(100ms))
            seen.push_back(std::move(*message));
    }
}

/// Espera (con plazo) a que `engine.panic.on` valga `on`; el MIDI se aplica en el pump del motor, en otro hilo.
bool waitPanic(TestEngine& e, bool on, std::chrono::milliseconds timeout = 3s)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (e.state().at("engine").at("panic").at("on") == on)
            return true;
        std::this_thread::sleep_for(20ms);
    }
    return false;
}

/// Ejecuta `backlinedsp-cli <args>` y anota en `log` la orden, su salida y el código de salida (como CliDemoTests.cpp).
int cli(const std::string& log, const std::string& args)
{
    {
        std::ofstream out(log, std::ios::app | std::ios::binary);
        out << "\n$ backlinedsp-cli " << args << "\n";
    }
#if defined(_WIN32)
    const std::string command = "\"\"" + std::string(WS_CLI_EXE) + "\" " + args + " >> \"" + log + "\" 2>&1\"";
    const int code = std::system(command.c_str());
#else
    const std::string command = "\"" + std::string(WS_CLI_EXE) + "\" " + args + " >> \"" + log + "\" 2>&1";
    const int status = std::system(command.c_str());
    const int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
    std::ofstream out(log, std::ios::app | std::ios::binary);
    out << "[salida: " << code << "]\n";
    return code;
}

void note(const std::string& log, const std::string& text)
{
    std::ofstream out(log, std::ios::app | std::ios::binary);
    out << "\n# " << text << "\n";
}

std::uint64_t pongClockMs(TestEngine& e)
{
    REQUIRE(e.client.send(ClientMessage{Ping{77}}));
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    while (std::chrono::steady_clock::now() < deadline)
        if (const auto message = e.client.receive(200ms))
            if (const auto* pong = std::get_if<Pong>(&*message); pong && pong->seq == 77)
                return pong->clockMs;
    FAIL("sin pong");
    return 0;
}
} // namespace

TEST_CASE("ws050 engine: panic.set publishes engine.panic and notices without dirtying", "[ws050][engine][protocol]")
{
    TestEngine e(routingSession());
    auto state = e.state();
    CHECK(state.at("engine").at("panic").at("on") == false);
    CHECK(state.at("engine").at("panic").at("since").is_null());
    CHECK(state.at("session").at("dirty") == false);

    std::vector<ServerMessage> seen;
    REQUIRE(e.call(PanicSet{true}, &seen).ok);
    const auto on = findNotice(e, seen, "panic.on");
    REQUIRE(on.has_value());
    CHECK(*on == NoticeLevel::Warning);
    state = e.state();
    CHECK(state.at("engine").at("panic").at("on") == true);
    REQUIRE(state.at("engine").at("panic").at("since").is_number_unsigned());
    const auto since = state.at("engine").at("panic").at("since").get<std::uint64_t>();
    CHECK(state.at("session").at("dirty") == false); // un control, no una edición

    seen.clear();
    REQUIRE(e.call(PanicSet{true}, &seen).ok); // sin cambio: sin aviso y el mismo `since`
    CHECK_FALSE(findNotice(e, seen, "panic.on").has_value());
    CHECK(e.state().at("engine").at("panic").at("since") == since);

    seen.clear();
    REQUIRE(e.call(PanicSet{false}, &seen).ok);
    const auto off = findNotice(e, seen, "panic.off");
    REQUIRE(off.has_value());
    CHECK(*off == NoticeLevel::Info);
    state = e.state();
    CHECK(state.at("engine").at("panic").at("on") == false);
    CHECK(state.at("engine").at("panic").at("since").is_null());
    CHECK(state.at("session").at("dirty") == false);

    // Al final: tras el primer `ping` el servidor espera latidos cada kPingIntervalMs y daría por caído a este cliente
    // de prueba (que no los manda) durante las esperas de arriba.
    const auto clock = pongClockMs(e);
    CHECK(since <= clock);     // el mismo reloj que `since`: la UI calcula "desde hace N s"
    CHECK(clock < 3'600'000u); // ms desde que arrancó este motor de prueba, no un reloj de época
}

TEST_CASE("ws050 engine: panic.set is allowed in SHOW and snapshot.recall keeps it", "[ws050][engine][show]")
{
    TestEngine e(routingSession());
    REQUIRE(e.call(ShowSet{true}).ok);
    const auto result = e.call(PanicSet{true});
    CHECK(result.ok);
    CHECK(errorCodeOf(result).empty());
    CHECK(errorCodeOf(e.call(ControlLearnStart{panicAction(), ""})) == "show.locked"); // learn sigue bloqueado

    REQUIRE(e.call(SnapshotRecall{SnapshotId{1}}).ok);
    auto state = e.state();
    CHECK(state.at("engine").at("panic").at("on") == true);
    CHECK(state.at("engine").at("showLocked") == true);
    CHECK(state.at("activeSnapshot") == "sn1");

    REQUIRE(e.call(PanicSet{false}).ok); // también se quita en SHOW
    CHECK(e.state().at("engine").at("panic").at("on") == false);
}

TEST_CASE("ws050 engine: learned MIDI panic bindings work in SHOW", "[ws050][engine][midi]")
{
    TestEngine e(routingSession());
    REQUIRE(e.call(ControlBindingAdd{*parseMidiSource("note:1:40"), panicAction(), "Panico"}).ok);
    REQUIRE(e.call(ControlBindingAdd{*parseMidiSource("pc:2:9"), panicAction(), ""}).ok);
    auto state = e.state();
    CHECK(state.at("control").at("map").at("bindings").at("bd1").at("action").at("kind") == "panic");
    REQUIRE(e.call(ShowSet{true}).ok);

    // Note: momentáneo mientras se mantiene.
    REQUIRE(e.inbox->push({MidiKind::Note, 1, 40, 100}));
    CHECK(waitPanic(e, true));
    REQUIRE(e.inbox->push({MidiKind::NoteOff, 1, 40, 0}));
    CHECK(waitPanic(e, false));

    // PC: alterna.
    REQUIRE(e.inbox->push({MidiKind::ProgramChange, 2, 9, 0}));
    CHECK(waitPanic(e, true));
    REQUIRE(e.inbox->push({MidiKind::ProgramChange, 2, 9, 0}));
    CHECK(waitPanic(e, false));

    // Sin errores de acción; el Note Off no llega al monitor de WS-062 (sólo PC, Note y CC).
    state = e.state();
    CHECK(state.at("control").at("lastError").is_null());
    if (!state.at("control").at("lastMessage").is_null())
    {
        const auto kind = state.at("control").at("lastMessage").at("kind").get<std::string>();
        CHECK((kind == "note" || kind == "programChange"));
    }
}

TEST_CASE("ws050 cli demo panic against a real engine", "[cli][ws050]")
{
    const char* logPath = std::getenv("WS_CLI_DEMO_LOG_WS050");
    if (!logPath)
        SKIP("define WS_CLI_DEMO_LOG_WS050=<archivo> para generar la sesion de ejemplo de backlinedsp-cli panic");
    const std::string log = logPath;
    std::remove(log.c_str());

    TestEngine e(routingSession());
    const auto panicState = [&e]
    {
        return e.state().at("engine").at("panic").dump() +
               ", session.dirty = " + e.state().at("session").at("dirty").dump();
    };
    note(log,
         "Motor real (EngineImpl, sin audio) con la sesion del fixture: ch1 con pl1 y pl2, ch2-ch4, el bus ch5 y sn1.");
    note(log, "engine.panic al arrancar: " + panicState());

    note(log, "1. Activar, repetir (sin cambio: sin aviso) y desactivar. Cada cambio publica engine.panic y un notice");
    CHECK(cli(log, "panic on") == 0);
    note(log, "   engine.panic: " + panicState());
    CHECK(cli(log, "panic on") == 0);
    CHECK(cli(log, "panic off") == 0);
    note(log, "   engine.panic: " + panicState());

    note(log, "2. Modo SHOW: panic.set sigue permitido, un snapshot.recall no lo quita y aprender sigue bloqueado");
    CHECK(cli(log, "show on") == 0);
    CHECK(cli(log, "panic on") == 0);
    CHECK(cli(log, "cmd snapshot.recall \"{\\\"snapshotId\\\":\\\"sn1\\\"}\"") == 0);
    note(log, "   engine.panic tras el recall: " + panicState());
    CHECK(cli(log, "learn panic Panico") == 1);
    CHECK(cli(log, "panic off") == 0);
    CHECK(cli(log, "show off") == 0);

    note(log,
         "3. Binding MIDI: learn panic y la nota 40 (canal 1) por la bandeja simulada; despues, en SHOW, la nota es "
         "momentanea");
    CHECK(cli(log, "learn panic Panico") == 0);
    REQUIRE(e.inbox->push({MidiKind::Note, 1, 40, 100}));
    REQUIRE(e.waitForDelta("midi").has_value());
    REQUIRE(e.inbox->push({MidiKind::NoteOff, 1, 40, 0})); // soltar la tecla del learn: el pánico sigue apagado
    CHECK(cli(log, "bindings") == 0);
    CHECK(cli(log, "show on") == 0);
    REQUIRE(e.inbox->push({MidiKind::Note, 1, 40, 100}));
    CHECK(waitPanic(e, true));
    note(log, "   nota 40 pulsada (MIDI simulado): " + panicState());
    REQUIRE(e.inbox->push({MidiKind::NoteOff, 1, 40, 0}));
    CHECK(waitPanic(e, false));
    note(log, "   nota 40 soltada: " + panicState());
    CHECK(cli(log, "show off") == 0);

    note(log, "4. Uso incorrecto");
    CHECK(cli(log, "panic maybe") == 2);
}
