// WS-230 (d): los dos avisos nuevos sobre el motor REAL en proceso (carpeta de datos temporal dentro de build/, puertos
// propios, audio SIMULADO, sin lanzar nada): (1) el motor lee `migration.json` y entrega `data.migrated` /
// `data.migrationPostponed` al cliente que conecta, y la interfaz lo enseña UNA vez en la franja; (2) el motor abre una
// sesión antigua (`workstage.session`) como importación, publica `session.importedFrom` y la interfaz avisa que al
// guardar se creará el `.backline`; al guardar, el aviso se va. Sin ventanas y sin entrada simulada. Nombres de caso
// sólo ASCII.

#include "AlertsProbe.h"
#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/rack/EngineNotices.h"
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

/// Lo que `main` deja en `<datos>/migration.json` tras migrar (el motor lo lee al arrancar).
std::string migrationRecord(const char* status, bool announced)
{
    return std::string("{\n  \"status\": \"") + status +
           "\",\n  \"from\": \"C:/Datos/Workstage\",\n  \"to\": \"C:/Datos/BacklineDSP\",\n  \"at\": "
           "\"2026-11-23T10:00:00\",\n  \"files\": 9,\n  \"pending\": [],\n  \"announced\": " +
           (announced ? "true" : "false") + "\n}\n";
}

struct Rig
{
    Rig(const std::string& startup, const std::string& record)
        : engine(
              liveSession(),
              [&](EngineOptions& options)
              {
                  options.firstPort = nextPort();
                  options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                  options.autosave = false;
                  options.audio = EngineAudioMode::Device;
                  options.audioEngineFactory = [] { return std::make_unique<audio_detail::SimulatedAudioEngine>(); };
                  options.uiRelaunch = UiRelaunchMode::Off; // WS-198: jamás On en una prueba
                  options.sessionFile = startupFile;
              },
              [&](const fs::path& dir)
              {
                  startupFile = dir / "arranque.wstage";
                  std::ofstream out(startupFile, std::ios::binary);
                  out << startup;
                  if (!record.empty())
                  {
                      std::ofstream rec(dir / "migration.json", std::ios::binary);
                      rec << record;
                  }
              })
    {
        FontRegistry::instance().ensureLoaded();
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(source, o);
        shell->setSize(1366, 768);
        shell->setInputsProvider([this] { return ShellInputs{source.state().connection, source.hasState(), {}}; });
        SettingsInfo info;
        info.appVersion = "0.0.1"; // la del motor de prueba: sin aviso de versiones
        shell->setSettingsInfo(info);
        source.setOutcomeListener(
            [this](const CommandOutcome& outcome)
            {
                outcomes.push_back(outcome);
                shell->showOutcome(outcome);
            });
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
                       shell->refresh(juce::Time::getMillisecondCounter());
                   },
                   timeout)
            .ok;
    }

    long count(const std::string& code) const
    {
        return std::count_if(outcomes.begin(), outcomes.end(),
                             [&](const CommandOutcome& o) { return o.type == "notice" && o.errorCode == code; });
    }

    fs::path startupFile;
    TestEngine engine;
    ProtocolRackSource source;
    std::unique_ptr<AppShell> shell;
    double clock = 0.0;
    std::vector<CommandOutcome> outcomes;
};
} // namespace

TEST_CASE("ws230d real: the engine hands the migration notice to the UI and the strip shows it once",
          "[ws230][ws230d][real]")
{
    Rig rig(fixtureText("session-v1-example.backline"), migrationRecord("moved", false));
    alertsprobe::AlertsProbe strip(*rig.shell);
    REQUIRE(rig.waitFor([&] { return strip.count() >= 1 && strip.queue().items()[0].key == kKeyDataMigration; }));
    CHECK(rig.count("data.migrated") == 1);
    const auto text = strip.queue().items()[0].text;
    CHECK(text == "Tus ajustes, plugins y plantillas de Workstage se han movido a BacklineDSP. Workstage ya no los "
                  "encontrar\xC3\xA1.");
    REQUIRE(rig.shell->noticeCenter().find(kKeyDataMigration) != nullptr);
    CHECK_FALSE(rig.shell->noticeCenter().find(kKeyDataMigration)->warning);
    // El motor ya lo anunció (`announced`): no hay una segunda entrega al refrescar.
    rig.waitFor([&] { return false; }, 400ms);
    CHECK(rig.count("data.migrated") == 1);
    CHECK(rig.shell->noticeCenter().size() == 1);
    std::cout << "[08] ws230d real: aviso de migracion en la franja: " << text << "\n";
}

TEST_CASE("ws230d real: a postponed migration reaches the UI as a warning", "[ws230][ws230d][real]")
{
    Rig rig(fixtureText("session-v1-example.backline"), migrationRecord("postponed", false));
    alertsprobe::AlertsProbe strip(*rig.shell);
    REQUIRE(rig.waitFor([&] { return strip.count() >= 1 && strip.queue().items()[0].key == kKeyDataMigration; }));
    CHECK(rig.count("data.migrationPostponed") == 1);
    CHECK(strip.queue().items()[0].text ==
          "Workstage sigue abierto: ci\xC3\xA9rralo y vuelve a abrir BacklineDSP para traer tus ajustes.");
    REQUIRE(rig.shell->noticeCenter().find(kKeyDataMigration) != nullptr);
    CHECK(rig.shell->noticeCenter().find(kKeyDataMigration)->warning);
}

TEST_CASE("ws230d real: opening an old workstage.session shows the import notice and saving removes it",
          "[ws230][ws230d][real]")
{
    Rig rig(fixtureText("legacy/session-v1-example.wstage"), {});
    alertsprobe::AlertsProbe strip(*rig.shell);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().sessionImportedFrom.empty(); }));
    REQUIRE(rig.waitFor([&] { return strip.count() >= 1 && strip.queue().items()[0].key == kKeySessionImport; }));
    const auto& state = rig.source.state();
    CHECK(state.sessionPath.size() > std::string(".backline").size());
    CHECK(state.sessionPath.substr(state.sessionPath.size() - 9) == ".backline");
    CHECK(state.sessionImportedFrom.substr(state.sessionImportedFrom.size() - 7) == ".wstage");
    const auto text = strip.queue().items()[0].text;
    CHECK(text == textSessionImported(state.sessionPath));
    CHECK(text.find("Esta sesi\xC3\xB3n es de Workstage.") == 0);
    CHECK(text.find("arranque.backline") != std::string::npos);
    CHECK(text.find("El archivo .wstage original no se modifica.") != std::string::npos);
    std::cout << "[08] ws230d real: aviso de importacion en la franja: " << text << "\n";

    // Guardar crea el `.backline`; el motor deja de decir `importedFrom` y el aviso se va.
    const auto original = rig.startupFile;
    const auto before = fs::file_size(original);
    rig.engine.call(SessionSave{});
    REQUIRE(rig.waitFor([&] { return rig.source.state().sessionImportedFrom.empty(); }));
    REQUIRE(rig.waitFor([&] { return strip.count() == 0; }));
    CHECK(fs::exists(fs::path(state.sessionPath)));
    CHECK(fs::file_size(original) == before); // el .wstage original no se toca
}
