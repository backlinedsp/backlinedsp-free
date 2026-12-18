// WS-225 (b): el buzón de medidores de ProtocolRackSource no pierde el pico más alto cuando llegan dos cuadros antes de
// que la interfaz consuma el primero (la luz de pico de la vista general depende de ello). Servidor de mentira que
// manda dos cuadros seguidos mientras la fuente NO se actualiza: la lectura que queda lleva el pico del primero (0
// dBFS) y el RMS del último. También se fija que un cuadro solo se ve como antes. Sin protocolo nuevo ni suscripciones
// nuevas. Nombres de TEST_CASE sólo ASCII; etiqueta [ws225b].

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "protocol/ProtocolServerImpl.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <mutex>
#include <random>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
constexpr const char* kToken = "tok-ws225b-0123456789";

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

class QuietHandler : public CommandHandler
{
public:
    std::variant<Welcome, ErrorInfo> onHello(const ClientInfo&, const Hello&) override
    {
        Welcome welcome;
        welcome.engineVersion = "test";
        welcome.product = "Fake";
        welcome.instanceId = "fake";
        welcome.limits = kReferenceLimits;
        return welcome;
    }
    Pong makePong(std::uint64_t seq) override
    {
        return Pong{seq, 1, 0};
    }
    StateFull makeStateFull() override
    {
        return StateFull{1, R"({"channelOrder":["ch1","ch2"],
            "channels":{"ch1":{"name":"A","kind":"input","in":[1],"out":[1],"gainDb":0.0,"mute":false,"chain":[]},
                        "ch2":{"name":"B","kind":"input","in":[2],"out":[2],"gainDb":0.0,"mute":false,"chain":[]}},
            "plugins":{},"snapshotOrder":[],"snapshots":{},"activeSnapshot":null,
            "engine":{"audio":{"state":"running","sampleRate":48000,"bufferSize":64,"cpuLoad":0.5},"showLocked":false},
            "session":{"name":"Picos"}})"};
    }
    void onCommand(const ClientInfo&, const CommandEnvelope& envelope, ReplyFn reply) override
    {
        Result result;
        result.requestId = envelope.requestId;
        result.ok = true;
        result.revision = 1;
        reply(std::move(result));
    }
    void onDisconnected(const ClientInfo&, bool) override
    {
    }
};

MetersFrame frameWith(std::uint64_t seq, float peak1, float rms1, float peak2)
{
    MetersFrame frame;
    frame.seq = seq;
    frame.readings = {{{MeterPoint::ChannelPost, 1, 0}, peak1, rms1},
                      {{MeterPoint::ChannelPost, 2, 0}, peak2, 0.01f},
                      {{MeterPoint::PhysicalInput, 1, 0}, peak1, rms1}};
    return frame;
}

struct Rig
{
    Rig()
    {
        ServerConfig config;
        config.firstPort = nextPort();
        config.lastPort = static_cast<std::uint16_t>(config.firstPort + 4);
        config.localToken = kToken;
        config.instanceId = "fake";
        config.engineVersion = "test";
        started = server.start(config, handler);
        REQUIRE(started.ok);
        pumper = std::make_unique<PumpThread>(
            [this]
            {
                server.pump();
                std::vector<MetersFrame> frames;
                {
                    std::lock_guard lock(mutex);
                    frames.swap(outbox);
                }
                for (const auto& f : frames)
                    server.sendMeters(f); // desde el hilo que hace de main, como el motor
            });
        source.connect("127.0.0.1", started.port, kToken);
        REQUIRE(waitFor([&] { return source.hasState(); }));
    }
    template <typename Pred> bool waitFor(Pred done)
    {
        const auto deadline = std::chrono::steady_clock::now() + 6s;
        while (std::chrono::steady_clock::now() < deadline)
        {
            clock += 0.01;
            source.update(clock);
            if (done())
                return true;
            std::this_thread::sleep_for(2ms);
        }
        return false;
    }
    /// Manda los cuadros y espera a que la red los entregue, SIN actualizar la fuente (la interfaz no los consume).
    void sendWithoutConsuming(std::vector<MetersFrame> frames)
    {
        {
            std::lock_guard lock(mutex);
            for (auto& f : frames)
                outbox.push_back(std::move(f));
        }
        std::this_thread::sleep_for(500ms);
    }
    ~Rig()
    {
        pumper.reset();
        source.disconnect();
    }

    QuietHandler handler;
    ProtocolServerImpl server;
    ServerStartResult started;
    std::mutex mutex;
    std::vector<MetersFrame> outbox;
    std::unique_ptr<PumpThread> pumper;
    ProtocolRackSource source;
    double clock = 0.0;
};
} // namespace

TEST_CASE("ws225b source: two frames before one update keep the highest peak per meter", "[ws225b][source][meters]")
{
    Rig rig;
    // Primero 0 dBFS en el canal 1 y -40 dBFS en el 2; después, cuadro tranquilo: el segundo llega antes del primer
    // consumo.
    rig.sendWithoutConsuming({frameWith(1, 1.0f, 0.1f, 0.01f), frameWith(2, 0.01f, 0.01f, 0.5f)});
    rig.source.update(rig.clock + 0.01);
    const auto one = rig.source.meters(ChannelId{1});
    const auto two = rig.source.meters(ChannelId{2});
    CHECK(one.out.peakDb == Catch::Approx(0.0f).margin(0.5)); // el pico del primer cuadro no se pierde
    CHECK(one.in.peakDb == Catch::Approx(0.0f).margin(0.5));  // también el de la entrada física
    CHECK(two.out.peakDb ==
          Catch::Approx(-6.0f).margin(0.5)); // el del 2 viene del segundo cuadro (el mayor de los dos)
    // El nivel mostrado (RMS) sigue siendo el del último cuadro: -40 dB, no -20.
    CHECK(one.out.rmsDb == Catch::Approx(-40.0f).margin(1.0));
}

TEST_CASE("ws225b source: a peak the interface already consumed does not come back with a later low frame",
          "[ws225b][source][meters]")
{
    Rig rig;
    rig.sendWithoutConsuming({frameWith(1, 1.0f, 0.1f, 0.01f)});
    rig.clock += 0.01;
    rig.source.update(rig.clock);
    CHECK(rig.source.meters(ChannelId{1}).out.peakDb == Catch::Approx(0.0f).margin(0.5)); // consumido: se ve a 0 dBFS
    // La caída del medidor mostrado lleva el pico a su suelo.
    for (int i = 0; i < 40; ++i)
    {
        rig.clock += 1.0;
        rig.source.update(rig.clock);
    }
    CHECK(rig.source.meters(ChannelId{1}).out.peakDb < -30.0f);
    // Llega un cuadro bajo (-40 dBFS): el pico viejo no se suma a él.
    rig.sendWithoutConsuming({frameWith(2, 0.01f, 0.01f, 0.01f)});
    rig.clock += 0.01;
    rig.source.update(rig.clock);
    CHECK(rig.source.meters(ChannelId{1}).out.peakDb == Catch::Approx(-40.0f).margin(1.0));
    CHECK(rig.source.meters(ChannelId{1}).in.peakDb == Catch::Approx(-40.0f).margin(1.0));
}

TEST_CASE("ws225b source: a single frame looks as before (what the strip meters show does not change)",
          "[ws225b][source][meters]")
{
    Rig rig;
    rig.sendWithoutConsuming({frameWith(1, 0.1f, 0.05f, 0.01f)});
    rig.source.update(rig.clock + 0.01);
    const auto one = rig.source.meters(ChannelId{1});
    CHECK(one.out.peakDb ==
          Catch::Approx(-20.0f).margin(0.5)); // 0,1 = -20 dB, sin sumar nada de ningun cuadro anterior
    CHECK(one.out.rmsDb == Catch::Approx(-26.02f).margin(1.0));
    CHECK(one.in.peakDb == Catch::Approx(-20.0f).margin(0.5));
    CHECK(rig.source.meters(ChannelId{2}).out.peakDb == Catch::Approx(-40.0f).margin(0.5));
}
