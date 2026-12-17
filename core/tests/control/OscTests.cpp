// Tests de OSC (WS-018) por loopback UDP con puerto efimero: entrada interpretada y salida de snapshot activo.

#include "PortBlocker.h"
#include "backlinedsp/control/Osc.h"
#include "protocol/EngineTexts.h"

#include <juce_osc/juce_osc.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace std::chrono_literals;

namespace
{
/// Drena el extremo hasta reunir `count` mensajes o agotar el tiempo.
std::vector<OscMessage> collect(OscEndpoint& endpoint, std::size_t count)
{
    std::vector<OscMessage> messages;
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    while (messages.size() < count && std::chrono::steady_clock::now() < deadline)
    {
        endpoint.drain([&](const OscMessage& message) { messages.push_back(message); });
        std::this_thread::sleep_for(2ms);
    }
    return messages;
}

/// Receptor de prueba para la salida: guarda lo que llega a su puerto efimero.
class Capture : private juce::OSCReceiver::Listener<juce::OSCReceiver::RealtimeCallback>
{
public:
    Capture()
    {
        REQUIRE(socket_.bindToPort(0));
        REQUIRE(receiver_.connectToSocket(socket_));
        receiver_.addListener(this);
    }
    ~Capture() override
    {
        receiver_.removeListener(this);
        receiver_.disconnect();
        socket_.shutdown();
    }

    std::uint16_t port() const
    {
        return static_cast<std::uint16_t>(socket_.getBoundPort());
    }

    bool waitForMessage()
    {
        std::unique_lock lock(mutex_);
        return cv_.wait_for(lock, 3s, [&] { return received_; });
    }

    juce::String address;
    int snapshotNumber = 0;
    juce::String snapshotName;

private:
    void oscMessageReceived(const juce::OSCMessage& message) override
    {
        std::lock_guard lock(mutex_);
        address = message.getAddressPattern().toString();
        if (message.size() >= 2 && message[0].isInt32() && message[1].isString())
        {
            snapshotNumber = message[0].getInt32();
            snapshotName = message[1].getString();
        }
        received_ = true;
        cv_.notify_all();
    }

    juce::DatagramSocket socket_;
    juce::OSCReceiver receiver_;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool received_ = false;
};
} // namespace

TEST_CASE("osc in: snapshot and parameter messages arrive interpreted", "[control][osc]")
{
    OscEndpoint endpoint;
    REQUIRE(endpoint.open(0, "", 0).empty());
    REQUIRE(endpoint.isOpen());
    REQUIRE(endpoint.inPort() != 0);

    juce::OSCSender sender;
    REQUIRE(sender.connect("127.0.0.1", endpoint.inPort()));
    REQUIRE(sender.send(juce::OSCMessage("/ws/snapshot/recall", 3)));
    REQUIRE(sender.send(juce::OSCMessage("/ws/snapshot/step", -1)));
    REQUIRE(sender.send(juce::OSCMessage("/ws/param/pl2/1001", 0.25f)));
    REQUIRE(sender.send(juce::OSCMessage("/ws/param/pl2/1001", 7.0f))); // se recorta a 1
    // Ignorados: direccion desconocida, id no valido, argumento de tipo equivocado, snapshot 0.
    REQUIRE(sender.send(juce::OSCMessage("/otra/cosa", 1)));
    REQUIRE(sender.send(juce::OSCMessage("/ws/param/xx/1001", 0.5f)));
    REQUIRE(sender.send(juce::OSCMessage("/ws/snapshot/recall", juce::String("tres"))));
    REQUIRE(sender.send(juce::OSCMessage("/ws/snapshot/recall", 0)));

    const auto messages = collect(endpoint, 4);
    std::this_thread::sleep_for(100ms); // por si llega algo mas de lo debido
    endpoint.drain([&](const OscMessage&) { FAIL("llego un mensaje que debia ignorarse"); });

    REQUIRE(messages.size() == 4);
    CHECK(messages[0].kind == OscMessage::Kind::SnapshotRecall);
    CHECK(messages[0].integer == 3);
    CHECK(messages[1].kind == OscMessage::Kind::SnapshotStep);
    CHECK(messages[1].integer == -1);
    CHECK(messages[2].kind == OscMessage::Kind::ParamSet);
    CHECK(messages[2].plugin == PluginId{2});
    CHECK(messages[2].param == ParamId{1001});
    CHECK_THAT(messages[2].value, Catch::Matchers::WithinAbs(0.25, 1e-6));
    CHECK_THAT(messages[3].value, Catch::Matchers::WithinAbs(1.0, 1e-6));
    CHECK(endpoint.dropped() == 0);
}

TEST_CASE("osc out: snapshot/active is emitted to the configured host", "[control][osc]")
{
    Capture capture;
    OscEndpoint endpoint;
    REQUIRE(endpoint.open(0, "127.0.0.1", capture.port()).empty());
    endpoint.sendActiveSnapshot(SnapshotId{3}, "Cancion 3");
    REQUIRE(capture.waitForMessage());
    CHECK(capture.address == "/ws/snapshot/active");
    CHECK(capture.snapshotNumber == 3);
    CHECK(capture.snapshotName == "Cancion 3");
}

TEST_CASE("osc: sending without output configured is a no-op and the endpoint can be reopened", "[control][osc]")
{
    OscEndpoint endpoint;
    REQUIRE(endpoint.open(0, "", 0).empty());
    endpoint.sendActiveSnapshot(SnapshotId{1}, "nada"); // sin salida: no hace nada ni falla
    endpoint.close();
    CHECK_FALSE(endpoint.isOpen());
    CHECK(endpoint.inPort() == 0);
    REQUIRE(endpoint.open(0, "", 0).empty());
    CHECK(endpoint.inPort() != 0);
}

// WS-334 (2a3): el motivo de un fallo al abrir el OSC tiene forma (qué falló y con qué puertos) y su texto en español
// sale de la misma fila que el catálogo: el de siempre, carácter a carácter.
TEST_CASE("ws334 osc: a busy port is reported with its kind and the Spanish text stays", "[osc][ws334]")
{
    testing::UdpPortBlocker blocker; // otro socket ocupa el puerto en exclusiva
    REQUIRE(blocker.port() != 0);
    OscEndpoint endpoint;
    const auto text = endpoint.open(blocker.port(), "", 0);
    CHECK(text == "No se pudo abrir el puerto OSC UDP " + std::to_string(blocker.port()) +
                      " (\xC2\xBF"
                      "est\xC3\xA1 en uso?)");
    CHECK(endpoint.lastFailure().kind == OscOpenFailure::Kind::InPortBusy);
    CHECK(endpoint.lastFailure().inPort == blocker.port());
    CHECK(text == engine_texts::controlOscInPortBusy(blocker.port()).message);
    CHECK_FALSE(endpoint.isOpen());

    // Abrir bien borra el fallo anterior.
    REQUIRE(endpoint.open(0, "", 0).empty());
    CHECK(endpoint.lastFailure().kind == OscOpenFailure::Kind::None);
}
