// WS-145: demostración con el motor real (en proceso, audio simulado) de «cue» en la interfaz: guardar un cue nuevo
// desde la pantalla Cues y comprobar que se llama «Cue N», y recuperar uno antiguo (nombre «Snapshot N» de una beta
// anterior) con su nombre intacto. Sin ventanas, sin dispositivos y sin entrada del sistema. Con WS_145_OUT=<carpeta>
// guarda PNG `d-08-NN-*-real.png`; las líneas «[08]» van a la salida estándar (08-funcionamiento.log). Nombres de
// TEST_CASE sólo ASCII.

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "backlinedsp/ui/rack/RackLogic.h"
#include "backlinedsp/ui/rack/SnapshotLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <random>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

/// Sesión «de una beta anterior»: tres snapshots, uno con el nombre por defecto antiguo «Snapshot 1».
SessionModel oldSession()
{
    auto session = routingSession();
    REQUIRE_FALSE(session.snapshots.empty());
    session.snapshots[0].name = "Snapshot 1";
    for (std::uint32_t id = 2; id <= 3; ++id)
    {
        auto extra = session.snapshots[0];
        extra.id = SnapshotId{id};
        extra.name = id == 2 ? "Estrofa" : "Snapshot 3";
        extra.keyTrigger.clear();
        extra.trigger.reset();
        session.snapshots.push_back(extra);
    }
    session.nextId.sn = 4;
    return session;
}

void savePng(juce::Component& c, const std::string& dir, const std::string& name)
{
    if (dir.empty())
        return;
    const auto image = c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
    const juce::File file = juce::File(juce::String(dir)).getChildFile(juce::String(name));
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "[08] guardado " << file.getFullPathName() << "\n";
}

std::string names(const RackState& st)
{
    std::string out;
    for (const auto& s : st.snapshots)
        out += (out.empty() ? "" : " | ") + s.name;
    return out;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws145 real engine: a new cue is named Cue N and an old one keeps its saved name",
                 "[ws145][real][realengine]")
{
    const char* outEnv = std::getenv("WS_145_OUT");
    const std::string out = outEnv != nullptr ? outEnv : "";
    TestEngine engine(oldSession(),
                      [&](EngineOptions& o)
                      {
                          o.firstPort = nextPort();
                          o.lastPort = static_cast<std::uint16_t>(o.firstPort + 4);
                          o.limits = EditionLimits::unlimited();
                      });
    ProtocolRackSource source;
    double clock = 0.0;
    const auto waitFor = [&](auto done)
    {
        return backlinedsp::testing::waitUntil(
                   done,
                   [&]
                   {
                       clock += 0.01;
                       source.update(clock);
                   },
                   10000ms)
            .ok;
    };
    AppShellOptions options;
    options.animate = false;
    options.autoRefresh = false;
    AppShell shell(source, options);
    shell.setSize(1366, 768);
    shell.setTextFocusProbe([] { return false; });
    shell.setInputsProvider([&] { return ShellInputs{source.state().connection, source.hasState(), {}}; });
    source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
    REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
    shell.refresh(100);
    REQUIRE(source.state().snapshots.size() == 3);

    // 1. Pantalla Cues con la sesión antigua: los nombres guardados no se tocan.
    CHECK(shell.rack().runAction("view:snapshots") == "ok");
    shell.refresh(150);
    std::cout << "[08] 1. sesion antigua cargada en el motor real: " << names(source.state()) << "\n";
    std::cout << "[08]    encabezado de la lista: «" << snapshotCountText(source.state()) << "»\n";
    CHECK(snapshotCountText(source.state()) == "Cues (3)");
    CHECK(source.state().snapshots[0].name == "Snapshot 1");
    CHECK(source.state().snapshots[2].name == "Snapshot 3");
    savePng(shell, out, "d-08-01-cues-sesion-antigua-motor-real.png");

    // 2. Guardar un cue nuevo (botón «Guardar nuevo»): el motor lo guarda y se llama «Cue 4».
    CHECK(shell.rack().runAction("snapshot:save").substr(0, 2) == "ok");
    REQUIRE(waitFor([&] { return source.state().snapshots.size() == 4; }));
    shell.refresh(200);
    std::cout << "[08] 2. guardado un cue nuevo contra el motor real: " << names(source.state()) << "\n";
    std::cout << "[08]    aviso: texto de la barra «" << snapshotText(source.state()) << "», encabezado «"
              << snapshotCountText(source.state()) << "»\n";
    CHECK(source.state().snapshots[3].name == "Cue 4");
    CHECK(snapshotCountText(source.state()) == "Cues (4)");
    CHECK(snapshotText(source.state()) == "Cue 4"); // nombre por defecto: sin repetirlo («Cue 4: Cue 4»)
    savePng(shell, out, "d-08-02-cue-nuevo-motor-real.png");

    // 3. Recuperar el antiguo «Snapshot 1»: el motor lo activa y su nombre sigue igual en la barra.
    CHECK(shell.rack().runAction("snapshot:recall:1") == "ok");
    REQUIRE(waitFor([&] { return source.state().activeSnapshotIndex == 0; }));
    shell.refresh(200);
    std::cout << "[08] 3. recuperado el cue antiguo 1 en el motor real: activo = «"
              << source.state().snapshots[static_cast<std::size_t>(source.state().activeSnapshotIndex)].name
              << "», texto de la barra «" << snapshotText(source.state()) << "»\n";
    CHECK(source.state().snapshots[0].name == "Snapshot 1");
    CHECK(snapshotText(source.state()).rfind("Cue 1: Snapshot 1", 0) == 0);
    savePng(shell, out, "d-08-03-recall-cue-antiguo-motor-real.png");
}
