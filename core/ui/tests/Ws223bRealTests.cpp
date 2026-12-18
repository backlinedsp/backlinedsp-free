// WS-223 (b-CA4): el resumen de la carga sobre el motor REAL en proceso (carpeta de datos temporal, puertos propios,
// audio SIMULADO, sin lanzar nada). El motor arranca con una sesión que da varios avisos (ganancia de entrada a +18 dB,
// un envío a un canal inexistente y cosas de otra versión) y la interfaz enseña UN solo aviso en la franja con el
// recuento correcto; «Ver detalles» lista las líneas con el texto del motor TAL CUAL. Sin ventanas y sin entrada
// simulada. Nombres de caso sólo ASCII.

#include "AlertsProbe.h"
#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/FontRegistry.h"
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

/// La sesión «del futuro» de WS-195 con la ganancia de entrada del primer canal a +18 dB y un envío a un canal que no
/// existe.
std::string messySession()
{
    auto text = fixtureText("ws195-future-full.backline");
    const std::string gain = "\"gainDb\": 0.0,";
    if (const auto at = text.find(gain); at != std::string::npos)
        text.insert(at, "\"inputGainDb\": 18.0,\n      ");
    if (const auto at = text.find("\"to\": \"ch4\""); at != std::string::npos)
        text.replace(at, std::string("\"to\": \"ch4\"").size(), "\"to\": \"ch99\"");
    return text;
}

struct Rig
{
    explicit Rig(const std::string& startup)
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
        // Como AppRoot: lo que la fuente reenvía llega a la shell (y aquí también a la lista de pruebas).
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

    fs::path startupFile;
    TestEngine engine;
    ProtocolRackSource source;
    std::unique_ptr<AppShell> shell;
    double clock = 0.0;
    std::vector<CommandOutcome> outcomes;
};
} // namespace

TEST_CASE("ws223b real: a session that gives several notices shows ONE strip with the right count and the engine lines "
          "in the details",
          "[ws223][real][summary]")
{
    Rig rig(messySession());
    alertsprobe::AlertsProbe strip(*rig.shell);
    REQUIRE(rig.waitFor([&] { return strip.count() == 1 && strip.queue().items()[0].key == "load.summary"; }));

    // Lo que el motor mandó como avisos de carga.
    std::vector<CommandOutcome> load;
    for (const auto& o : rig.outcomes)
        if (o.type == "notice" && o.loadId != 0)
            load.push_back(o);
    const auto codes = [&]
    {
        std::string s;
        for (const auto& o : load)
            s += o.errorCode + " ";
        return s;
    }();
    INFO("avisos de carga: " << codes);
    REQUIRE(load.size() >= 3);
    const auto foreign = std::count_if(load.begin(), load.end(), [](const CommandOutcome& o)
                                       { return o.errorCode == "session.foreignDataKept"; });
    const auto corrected = static_cast<int>(load.size()) - static_cast<int>(foreign);
    CHECK(foreign == 1);
    CHECK(corrected >= 2); // la ganancia a +18 y el envío a un canal que no existe
    CHECK(std::any_of(load.begin(), load.end(),
                      [](const CommandOutcome& o) { return o.errorCode == "session.inputGainClamped"; }));

    // Un solo aviso, con el recuento correcto y sin avisos sueltos.
    const auto& report = rig.shell->loadTracker().report();
    CHECK(report.corrected == corrected);
    CHECK(report.foreign);
    CHECK(report.missing == 0);
    // Cada línea lleva la etiqueta de lo que el motor hizo con ello (los siete avisos de la sesión de prueba).
    const auto labelled = [&](const char* label)
    {
        return std::count_if(report.lines.begin(), report.lines.end(),
                             [&](const DetailLine& l) { return l.label == label; });
    };
    CHECK(labelled("CONSERVADO") == 2);
    CHECK(labelled("DESCARTADO") == 2);
    CHECK(labelled("CORREGIDO") == 2);
    const auto expected = summaryText(report);
    CHECK(strip.queue().items()[0].text == expected);
    CHECK(expected.find("se corrigieron " + std::to_string(corrected) + " cosas") != std::string::npos);
    CHECK(expected.find("trae cosas de otra versión") != std::string::npos);
    CHECK(strip.count() == 1); // es el único aviso de la lista
    CHECK_FALSE(rig.shell->noticeVisible());
    std::cout << "[08] ws223b real: un solo aviso en la franja: " << expected << "\n";

    // «Ver detalles»: una línea por aviso, con el texto del motor tal cual y en el orden FALTA, CORREGIDO, OTRA
    // VERSIÓN.
    strip.actionButton(0)->onClick();
    auto& panel = rig.shell->noticePanel();
    REQUIRE(panel.isOpen());
    REQUIRE(panel.rowCount() == static_cast<int>(load.size()));
    for (int i = 0; i < panel.rowCount(); ++i)
    {
        std::string text;
        for (const auto& l : panel.rowLines(i))
            text += (text.empty() ? "" : " ") + l;
        const auto found =
            std::any_of(load.begin(), load.end(), [&](const CommandOutcome& o) { return o.message == text; });
        INFO("fila " << i << ": " << text);
        CHECK(found); // el texto del motor, sin reescribir
        std::cout << "[08]   " << i << ": " << text << "\n";
    }
    CHECK(rig.shell->getLocalBounds().contains(panel.cardBounds()));
    const auto last = panel.rowLines(panel.rowCount() - 1);
    CHECK(last.front().find("otra versi") != std::string::npos); // «OTRA VERSIÓN» al final
}

TEST_CASE("ws223b real: a session without anything to count shows no notice at all", "[ws223][real][summary]")
{
    Rig rig(fixtureText("ws195-golden-known.backline"));
    alertsprobe::AlertsProbe strip(*rig.shell);
    // Unas vueltas para que llegue todo lo que tenga que llegar.
    rig.waitFor([&] { return false; }, 1500ms);
    CHECK(strip.count() == 0);
    CHECK(rig.shell->noticeCenter().size() == 0);
    CHECK(rig.shell->loadTracker().report().lines.empty());
}
