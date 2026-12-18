// WS-195 (f): el aviso `session.foreignDataKept` sobre el motor REAL en proceso (ProtocolRackSource, carpeta de datos y
// puertos propios, audio SIMULADO: nunca un dispositivo real). Abrir una sesion con cosas de una version posterior
// manda UN `notice` a la interfaz con el texto aprobado; una sesion sin nada desconocido, ninguno. Los plugins de la
// sesion no se cargan (sin escaner, ningun .vst3). Sin ventanas y sin entrada simulada. Nombres de caso solo ASCII
// (ctest/Windows).

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
namespace fs = std::filesystem;

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

SessionModel liveSession()
{
    auto session = routingSession();
    session.audio.sampleRate = 48000.0;
    session.audio.bufferSize = 64;
    session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    return session;
}

std::string fixtureText(const char* name)
{
    std::ifstream in(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / name, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

struct Rig
{
    /// `startupFixture`: si no es nulo, el motor ARRANCA con esa sesion (como `--session`), antes de que se conecte la
    /// fuente.
    explicit Rig(const char* startupFixture = nullptr)
        : engine(
              liveSession(),
              [&](EngineOptions& options)
              {
                  options.firstPort = nextPort();
                  options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                  options.autosave = false;
                  options.audio = EngineAudioMode::Device;
                  options.audioEngineFactory = [] { return std::make_unique<audio_detail::SimulatedAudioEngine>(); };
                  if (startupFixture != nullptr)
                      options.sessionFile = startupFile;
              },
              [&](const fs::path& dir)
              {
                  if (startupFixture == nullptr)
                      return;
                  startupFile = dir / "arranque.wstage";
                  std::ofstream out(startupFile, std::ios::binary);
                  out << fixtureText(startupFixture);
              })
    {
        source.setOutcomeListener([this](const CommandOutcome& outcome) { outcomes.push_back(outcome); });
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
    }

    ~Rig()
    {
        source.disconnect();
    }

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = 15000ms)
    {
        return backlinedsp::testing::waitUntil(
                   done,
                   [&]
                   {
                       clock += 0.01;
                       source.update(clock);
                   },
                   timeout)
            .ok;
    }

    int noticesOf(const std::string& code) const
    {
        return static_cast<int>(std::count_if(outcomes.begin(), outcomes.end(), [&](const CommandOutcome& o)
                                              { return o.type == "notice" && o.errorCode == code; }));
    }

    fs::path write(const char* name, const std::string& text) const
    {
        const auto file = engine.dataDir.path / name;
        std::ofstream out(file, std::ios::binary);
        out << text;
        return file;
    }

    fs::path startupFile;
    TestEngine engine;
    ProtocolRackSource source;
    double clock = 0.0;
    std::vector<CommandOutcome> outcomes;
};
} // namespace

TEST_CASE(
    "ws195f real: a session with data of a later version sends ONE notice to the interface with the approved text",
    "[ws195f][ui][real]")
{
    Rig rig;
    const auto future = rig.write("futuro.wstage", fixtureText("ws195-future-full.backline"));
    rig.outcomes.clear();
    REQUIRE(rig.engine.call(SessionLoad{future.generic_string()}).ok);
    REQUIRE(rig.waitFor([&] { return rig.noticesOf("session.foreignDataKept") > 0; }));
    rig.waitFor([] { return false; }, 300ms); // por si hubiera un segundo aviso
    CHECK(rig.noticesOf("session.foreignDataKept") == 1);
    const auto notice = std::find_if(rig.outcomes.begin(), rig.outcomes.end(),
                                     [](const CommandOutcome& o) { return o.errorCode == "session.foreignDataKept"; });
    REQUIRE(notice != rig.outcomes.end());
    const std::string expected =
        "Esta sesi\xC3\xB3n trae cosas de otra versi\xC3\xB3n de BacklineDSP (m\xC3\xA1s nueva, "
        "o la Pro) que esta no usa: 2 "
        "asignaciones de control, 6 piezas de ruteo y otros ajustes. No se aplican, pero se "
        "guardan tal cual. Si cambias el "
        "ruteo de un canal que las tiene, las de ese canal se pierden.";
    CHECK(notice->message == expected);
    std::cout << "[08] real: sesion del futuro cargada; aviso a la interfaz «" << notice->message << "»\n";

    // Una sesion sin nada desconocido no da ninguno.
    const auto known = rig.write("conocida.wstage", fixtureText("ws195-golden-known.backline"));
    rig.outcomes.clear();
    REQUIRE(rig.engine.call(SessionLoad{known.generic_string()}).ok);
    rig.waitFor([] { return false; }, 500ms);
    CHECK(rig.noticesOf("session.foreignDataKept") == 0);
}

TEST_CASE("ws195f real: a startup session (--session) shows its notice once, also after the interface reconnects",
          "[ws195f][ui][real][startup]")
{
    // El caso normal: el motor arranca con la sesion (asociacion de .wstage, sesion reciente) y la interfaz se conecta
    // DESPUES.
    Rig rig("ws195-future-full.backline");
    REQUIRE(rig.waitFor([&] { return rig.noticesOf("session.foreignDataKept") > 0; }));
    rig.waitFor([] { return false; }, 400ms);
    CHECK(rig.noticesOf("session.foreignDataKept") == 1);

    // La interfaz se reconecta: el motor se lo manda otra vez, pero la fuente no lo vuelve a reenviar al aviso
    // flotante.
    rig.source.disconnect();
    rig.source.connect("127.0.0.1", rig.engine.started.port, rig.engine.discovery->token);
    REQUIRE(rig.waitFor(
        [&] { return rig.source.hasState() && rig.source.state().connection == ConnectionStatus::Connected; }));
    rig.waitFor([] { return false; }, 800ms);
    CHECK(rig.noticesOf("session.foreignDataKept") == 1);
    std::cout << "[08] real: arranque con sesion del futuro; avisos a la interfaz tras conectar: 1; tras reconectar: "
              << rig.noticesOf("session.foreignDataKept") << "\n";
}
