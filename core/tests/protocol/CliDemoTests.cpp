// Sesion de ejemplo de backlinedsp-cli contra un motor real (WS-025, CA3). Solo se ejecuta con
// WS_CLI_DEMO_LOG=<archivo>: lanza el ejecutable de backlinedsp-cli paso a paso y deja en el archivo cada orden, su
// salida y su codigo de salida. El MIDI se simula por la bandeja midiInbox (sin hardware). Sin la variable el test se
// omite. ASCII en el nombre (ctest/Windows).

#include "Ws025Support.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#if !defined(_WIN32)
#include <sys/wait.h>
#endif

using namespace backlinedsp;
using namespace backlinedsp::testing;

namespace
{
/// Ejecuta `backlinedsp-cli <args>` anadiendo al log la orden, su salida y el codigo de salida. Devuelve el codigo.
int cli(const std::string& log, const std::string& args)
{
    {
        std::ofstream out(log, std::ios::app | std::ios::binary);
        out << "\n$ backlinedsp-cli " << args << "\n";
    }
#if defined(_WIN32)
    // cmd.exe /c quita el primer y el ultimo comillado: la orden completa va entre comillas extra.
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
} // namespace

TEST_CASE("ws025 cli demo session against a real engine", "[cli][ws025]")
{
    const char* logPath = std::getenv("WS_CLI_DEMO_LOG");
    if (!logPath)
        SKIP("define WS_CLI_DEMO_LOG=<archivo> para generar la sesion de ejemplo del CLI");
    const std::string log = logPath;
    std::remove(log.c_str());

    TestEngine e(
        routingSession(), [](EngineOptions& options)
        { options.midiDeviceLister = [] { return std::vector<MidiDeviceInfo>{{"dev-1", "Mi Controlador"}}; }; },
        [](const std::filesystem::path& dataDir)
        {
            std::filesystem::create_directories(dataDir / "plugins");
            std::ofstream out(dataDir / "plugins" / "blacklist.json", std::ios::binary);
            out << R"({"version":1,"entries":[{"path":"C:/Plugins/malo.vst3","reason":"crashed","when":"2026-10-28T10:00:00Z"}]})";
        });

    note(log, "Motor real (EngineImpl) con la sesion del fixture: ch1 con pl1 y pl2, ch2, ch3, ch4 y el bus ch5. MIDI "
              "simulado.");
    note(log, "1. Crear un bus y enviar ch1 a el");
    CHECK(cli(log, "add-bus \"Bus FX\" --width=2") == 0);
    CHECK(cli(log, "send-add ch1 ch6") == 0);
    CHECK(cli(log, "send-add ch2 pl2 --pre") == 0);

    note(log, "2. Conectar en paralelo y ver la forma (`shape`)");
    CHECK(cli(log, "connect ch1 in pl2") == 0);
    CHECK(cli(log, "shapes") == 0);

    note(log, "3. Volver a lineal: primero se rechaza (hay una rama), luego se quita la rama y se acepta");
    CHECK(cli(log, "to-linear ch1") == 1);
    CHECK(cli(log, "disconnect ch1 in pl2") == 0);
    CHECK(cli(log, "to-linear ch1") == 0);
    CHECK(cli(log, "shapes") == 0);

    note(log, "4. Errores tipados: ciclo, extremo inexistente, canal que no es un bus");
    CHECK(cli(log, "connect ch1 pl2 pl1") == 1);
    CHECK(cli(log, "connect ch1 in pl99") == 1);
    CHECK(cli(log, "send-add ch1 ch3") == 1);

    note(log, "5. Modo SHOW: el routing se bloquea, el nivel de un envio no");
    CHECK(cli(log, "show on") == 0);
    CHECK(cli(log, "connect ch1 in pl2") == 1);
    CHECK(cli(log, "cmd send.set \"{\\\"channelId\\\":\\\"ch1\\\",\\\"nodeId\\\":\\\"nd1\\\",\\\"gainDb\\\":-9}\"") ==
          0);
    CHECK(cli(log, "show off") == 0);

    note(log, "6. MIDI learn: se arma desde el CLI y el CC 20 (canal 1) llega por la bandeja simulada");
    CHECK(cli(log, "devices") == 0);
    CHECK(cli(log, "learn mute ch1 \"Mute voz\"") == 0);
    CHECK(cli(log, "bindings") == 0);
    REQUIRE(e.inbox->push({MidiKind::ControlChange, 1, 20, 100}));
    REQUIRE(e.waitForDelta("midi").has_value());
    note(log, "   (llego el CC 20 canal 1: el motor creo el binding y publico un delta con cause.source = midi)");
    CHECK(cli(log, "bindings") == 0);

    note(log, "7. Lista negra del escaner");
    CHECK(cli(log, "blacklist") == 0);
    CHECK(cli(log, "unblacklist C:/Plugins/malo.vst3") == 0);
    CHECK(cli(log, "blacklist") == 0);
}

// --- WS-025 (b) ---
TEST_CASE("ws025b cli demo session against a real engine", "[cli][ws025b]")
{
    const char* logPath = std::getenv("WS_CLI_DEMO_LOG_B");
    if (!logPath)
        SKIP("define WS_CLI_DEMO_LOG_B=<archivo> para generar la sesion de ejemplo del CLI de WS-025 (b)");
    const std::string log = logPath;
    std::remove(log.c_str());

    TestEngine e(
        routingSession(), {},
        [](const std::filesystem::path& dataDir)
        {
            std::filesystem::create_directories(dataDir / "plugins");
            std::ofstream out(dataDir / "plugins" / "blacklist.json", std::ios::binary);
            out << R"({"version":1,"entries":[{"path":"C:/Plugins/malo.vst3","reason":"Crashed","when":"2026-10-28T10:00:00Z"}]})";
        });

    note(log, "Motor real (EngineImpl) con la sesion del fixture: ch1 con pl1 y pl2, ch2, ch3, ch4, el bus ch5 y sn1.");
    note(log, "1. Solo: se activa en ch2 y ch1, se quita en ch2 y se pide uno que no existe");
    CHECK(cli(log, "solo ch2 on") == 0);
    CHECK(cli(log, "solo ch1 on") == 0);
    CHECK(cli(log, "solo ch2 off") == 0);
    CHECK(cli(log, "solo ch99 on") == 1);
    note(log, "   (el estado publica channels.ch1.solo = true; la sesion no se ensucia)");
    CHECK(e.state().at("channels").at("ch1").at("solo") == true);
    CHECK(e.state().at("session").at("dirty") == false);

    note(log, "2. Copiar pl2 (con su estado) al canal ch2 y a un canal inexistente");
    CHECK(cli(log, "plugin-copy pl2 ch2 0") == 0);
    CHECK(cli(log, "plugin-copy pl2 ch99") == 1);

    note(log, "3. Color y tecla del snapshot sn1");
    CHECK(cli(log, "snapshot-colour sn1 #E5534B") == 0);
    CHECK(cli(log, "snapshot-key sn1 ctrl+1") == 0);
    CHECK(cli(log, "snapshot-key sn9 F1") == 1);
    const auto sn1 = e.state().at("snapshots").at("sn1");
    note(log, "   snapshots.sn1 en el estado: color " + sn1.at("color").dump() + ", keyTrigger " +
                  sn1.at("keyTrigger").dump() + ", channels " + std::to_string(sn1.at("channels").size()) +
                  ", plugins " + std::to_string(sn1.at("plugins").size()) + ", sends " +
                  std::to_string(sn1.at("sends").size()));

    note(log, "4. Modo SHOW: copiar se bloquea, el solo, el color y los xruns no");
    CHECK(cli(log, "show on") == 0);
    CHECK(cli(log, "plugin-copy pl1 ch3") == 1);
    CHECK(cli(log, "solo ch3 on") == 0);
    CHECK(cli(log, "snapshot-colour sn1 none") == 0);
    CHECK(cli(log, "reset-xruns") == 0);
    CHECK(cli(log, "show off") == 0);

    note(log, "5. Lista negra: la grafia vieja Crashed sale como crashed; quitar dos veces da un error explicito");
    CHECK(cli(log, "blacklist") == 0);
    CHECK(cli(log, "unblacklist C:/Plugins/malo.vst3") == 0);
    CHECK(cli(log, "unblacklist C:/Plugins/malo.vst3") == 1);
}
// --- fin WS-025 (b) ---
