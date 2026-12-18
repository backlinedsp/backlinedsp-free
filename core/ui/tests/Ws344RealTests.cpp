// WS-344, S2: reiniciar sólo la interfaz no para el motor. Contra el motor REAL en proceso (carpeta de datos temporal,
// puertos propios, sin ventanas, sin dispositivo de audio real y `uiRelaunch = Off`): la interfaz vieja se despide por
// `closeEngineForRestart` (la misma función que usa `AppRoot` en un reinicio por idioma: `bye` y NADA de
// `engine.shutdown`), el motor sigue vivo y una interfaz nueva se conecta a él y ve la misma sesión.
// WS-345 (a): la comprobación de «sin pérdida de interfaz» puede fallar de verdad. El motor lleva un vigilante de
// procesos FALSO; tras la despedida se declara muerto el proceso de la interfaz vieja con un fallo rápido, y un
// control en la misma prueba (otra «interfaz» que cierra SIN `bye`, como una caída) demuestra que el motor sí registra
// una pérdida (id 1) cuando corresponde: si la despedida del reinicio contara como caída, la del control sería la 2.
// Nombres de TEST_CASE sólo ASCII.

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/engine/UiSupervision.h"
#include "backlinedsp/ui/EngineExit.h"
#include "backlinedsp/ui/EngineOwnership.h"
#include "backlinedsp/ui/EngineProcess.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "protocol/EngineClient.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <mutex>
#include <random>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
std::uint16_t restartPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

/// Vigilante de procesos FALSO: sólo devuelve las muertes que la prueba declara (como en Ws198c2RealTests).
struct FakeWatchState
{
    std::mutex mutex;
    std::vector<ProcessExit> pending;
    void die(std::int64_t pid, std::uint32_t code)
    {
        std::lock_guard lock(mutex);
        pending.push_back({pid, code});
    }
};

class FakeWatch final : public ProcessWatch
{
public:
    explicit FakeWatch(std::shared_ptr<FakeWatchState> state) : state_(std::move(state))
    {
    }
    bool watch(std::int64_t) override
    {
        return true;
    }
    std::vector<ProcessExit> poll() override
    {
        std::lock_guard lock(state_->mutex);
        return std::exchange(state_->pending, {});
    }

private:
    std::shared_ptr<FakeWatchState> state_;
};

bool connectTo(ProtocolRackSource& source, TestEngine& engine)
{
    source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
    return waitUntil([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; },
                     [&] { source.update(0.0); }, 15000ms, "la fuente conectada")
        .ok;
}
} // namespace

TEST_CASE("ws344 real: the old interface says bye without shutdown and a new one adopts the same engine and session",
          "[ws344][real][restart]")
{
    const auto watch = std::make_shared<FakeWatchState>();
    TestEngine engine(routingSession(),
                      [&](EngineOptions& options)
                      {
                          options.firstPort = restartPort();
                          options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                          options.autosave = false;
                          options.audio = EngineAudioMode::Device;
                          options.audioEngineFactory = []
                          { return std::make_unique<audio_detail::SimulatedAudioEngine>(); };
                          options.role = EngineRole::Engine;
                          options.uiRelaunch = UiRelaunchMode::Off; // jamas On en una prueba
                          options.processWatchFactory = [watch] { return std::make_unique<FakeWatch>(watch); };
                          // sin `uiLauncherFactory`: nada puede abrir la aplicación
                      });

    std::string sessionBefore;
    std::size_t channelsBefore = 0;
    {
        ProtocolRackSource oldInterface;
        REQUIRE(connectTo(oldInterface, engine));
        sessionBefore = oldInterface.state().showName;
        channelsBefore = oldInterface.state().channels.size();
        REQUIRE(channelsBefore > 0);
        // Lo que hace `AppRoot` en un reinicio por idioma: `closeEngineForRestart` (`bye`, sin engine.shutdown y sin
        // matar al hijo propio, que aquí no existe).
        EngineProcess noChild;
        const auto report = closeEngineForRestart(oldInterface, noChild);
        CHECK(report.plan == ExitPlan::Leave);
    }
    // El proceso de la interfaz vieja termina (con un fallo rápido, como una caída si fuera por sorpresa); el motor
    // lo vigila y debe saber que se fue a propósito.
    watch->die(currentProcessId(), 0xC0000409u);
    // El motor lee las muertes cada `kUiPollIntervalMs` y espera `kUiRelaunchGraceMs` antes de dar una pérdida por
    // registrada: sin `bye` la pérdida aparecería a los 1,0-1,5 s. Hay que esperar MÁS que eso ANTES de conectar la
    // interfaz nueva (mismo pid: su `hello` borraría la pérdida pendiente y la comprobación no fallaría nunca).
    std::this_thread::sleep_for(std::chrono::milliseconds(kUiRelaunchGraceMs + 4 * kUiPollIntervalMs));
    CHECK_FALSE(engine.engine->shutdownRequested()); // el motor sigue: el audio no se corta

    ProtocolRackSource newInterface;
    REQUIRE(connectTo(newInterface, engine)); // la interfaz nueva adopta el mismo motor
    CHECK(newInterface.state().showName == sessionBefore);
    CHECK(newInterface.state().channels.size() == channelsBefore); // misma sesión, sin tocar
    CHECK_FALSE(engine.engine->shutdownRequested());
    // Con `bye` la salida no cuenta como caída: sin pérdida de interfaz registrada ni relanzamiento (aviso V1/V2).
    CHECK_FALSE(newInterface.state().lifecycle.uiLoss.has_value());

    // Control: la comprobación anterior puede fallar. Otra «interfaz» que cierra SIN `bye` y cuyo proceso muere deja
    // una pérdida registrada; sería la 2 si la despedida del reinicio ya hubiera contado como caída.
    {
        EngineClient::Options options;
        options.port = engine.started.port;
        options.token = engine.discovery->token;
        options.kind = ClientKind::DesktopUi;
        options.name = "ws344 control: interfaz que cae";
        options.processId = 7344;
        EngineClient dropped;
        REQUIRE(dropped.connect(options));
        std::this_thread::sleep_for(100ms);
        dropped.close(); // sin `bye`
        watch->die(7344, 0xC0000409u);
    }
    REQUIRE(waitUntil([&] { return newInterface.state().lifecycle.uiLoss.has_value(); },
                      [&] { newInterface.update(0.0); }, 15000ms, "la pérdida de control registrada")
                .ok);
    CHECK(newInterface.state().lifecycle.uiLoss->id == 1);
    newInterface.disconnect();
}
