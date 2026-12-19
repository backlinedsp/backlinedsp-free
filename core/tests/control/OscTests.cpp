// Tests de OSC (WS-018) por loopback UDP con puerto efimero: entrada interpretada y salida de snapshot activo.

#include "PortBlocker.h"
#include "backlinedsp/control/ControlMap.h"
#include "backlinedsp/control/Osc.h"
#include "control/ControlService.h"
#include "control/OscBindAddress.h"
#include "protocol/EngineTexts.h"

#include <juce_osc/juce_osc.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <chrono>
#include <condition_variable>
#include <iostream>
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
        REQUIRE(socket_.bindToPort(0, "127.0.0.1")); // WS-367 (a): sólo loopback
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

// WS-340: con el puerto ocupado al cargar la sesión, reaplicar los mismos ajustes (puerto ya libre) reintenta la
// apertura; con el OSC abierto, reaplicar no lo reabre ni lo corta.
TEST_CASE("ws340 osc: re-applying the same settings retries after a busy port and never reopens an open one",
          "[control][osc][ws340]")
{
    const testing::ScopedOscLoopbackBind loopbackBind; // WS-367 (a): también el reintento con éxito, sólo en loopback
    ControlMap map;
    {
        testing::UdpPortBlocker blocker;
        REQUIRE(blocker.port() != 0);
        map.osc = OscSettings{true, blocker.port(), "", 9001};

        ControlService service;
        service.configure(map);
        std::cout << "[ws340] 1 fallo: abierto=" << service.oscOpen() << " error=\"" << service.oscError() << "\"\n";
        CHECK_FALSE(service.oscOpen());
        CHECK(service.oscFailure().kind == OscOpenFailure::Kind::InPortBusy);
        CHECK(service.oscError() == engine_texts::controlOscInPortBusy(blocker.port()).message);

        service.configure(map); // sigue ocupado: sigue fallando con el mismo error
        CHECK_FALSE(service.oscOpen());
        CHECK(service.oscFailure().kind == OscOpenFailure::Kind::InPortBusy);
        CHECK(service.oscFailure().inPort == blocker.port());
    }

    // Con un servicio que sobrevive a la liberación del puerto.
    std::uint16_t freedPort = 0;
    ControlService service;
    {
        testing::UdpPortBlocker blocker;
        REQUIRE(blocker.port() != 0);
        freedPort = blocker.port();
        map.osc = OscSettings{true, freedPort, "", 9001};
        service.configure(map);
        REQUIRE_FALSE(service.oscOpen());
    }
    service.configure(map); // mismos ajustes, puerto libre
    std::cout << "[ws340] 2 reintento con el puerto libre: abierto=" << service.oscOpen()
              << " puerto=" << service.oscInPort() << "\n";
    REQUIRE(service.oscOpen());
    CHECK(service.oscInPort() == freedPort);
    CHECK(service.oscError().empty());
    CHECK(service.oscFailure().kind == OscOpenFailure::Kind::None);

    // Ya abierto con esos ajustes: no se reabre (el puerto sigue siendo el mismo y sigue abierto).
    service.configure(map);
    CHECK(service.oscOpen());
    CHECK(service.oscInPort() == freedPort);

    // Apagar el OSC lo cierra y limpia.
    map.osc.enabled = false;
    service.configure(map);
    std::cout << "[ws340] 3 apagado: abierto=" << service.oscOpen() << " error=\"" << service.oscError() << "\"\n";
    CHECK_FALSE(service.oscOpen());
    CHECK(service.oscError().empty());
}

// WS-340 (H-1): con el OSC apagado y un error pendiente, configure() lo limpia (sin la cláusula `!wanted && error`
// el error de la apertura fallida se quedaría pegado).
TEST_CASE("ws340 osc: turning the OSC off after a failed open clears the pending error", "[control][osc][ws340]")
{
    ControlMap map;
    ControlService service;
    testing::UdpPortBlocker blocker;
    REQUIRE(blocker.port() != 0);
    map.osc = OscSettings{true, blocker.port(), "", 9001};
    service.configure(map);
    REQUIRE_FALSE(service.oscOpen());
    REQUIRE_FALSE(service.oscError().empty());
    std::cout << "[ws340] H-1 fallo: error=\"" << service.oscError() << "\"\n";

    map.osc.enabled = false;
    service.configure(map);
    std::cout << "[ws340] H-1 apagado: error=\"" << service.oscError() << "\"\n";
    CHECK_FALSE(service.oscOpen());
    CHECK(service.oscError().empty());
    CHECK(service.oscFailure().kind == OscOpenFailure::Kind::None);
}

// WS-340 (H-2): reaplicar los mismos ajustes con el OSC abierto no reabre el socket. Con puerto 0 (efímero) cada
// apertura toma un puerto nuevo, así que un cierre y reapertura se notaría en `oscInPort()`.
TEST_CASE("ws340 osc: re-applying the same settings on an open OSC keeps the same socket", "[control][osc][ws340]")
{
    ControlMap map;
    map.osc = OscSettings{true, 0, "", 9001};
    ControlService service;
    service.configure(map);
    REQUIRE(service.oscOpen());
    const auto port = service.oscInPort();
    REQUIRE(port != 0);
    for (int i = 0; i < 5; ++i)
    {
        service.configure(map);
        std::cout << "[ws340] H-2 reaplicar " << i << ": puerto=" << service.oscInPort() << " (inicial " << port
                  << ")\n";
        REQUIRE(service.oscOpen());
        CHECK(service.oscInPort() == port);
    }
}

// WS-367 (a): la dirección de enlace del OSC se decide con una función pura; sin variable o con un valor no válido es
// la de siempre (todas las interfaces con puerto fijo, loopback con puerto 0). No se abre ningún socket en wildcard.
TEST_CASE("ws367 osc: the bind address is wildcard unless a valid IPv4 override says otherwise",
          "[control][osc][ws367]")
{
    CHECK(oscBindAddress(9000, "").empty());
    CHECK(oscBindAddress(0, "") == "127.0.0.1");
    CHECK(oscBindAddress(9000, "127.0.0.1") == "127.0.0.1");
    CHECK(oscBindAddress(9000, "192.168.1.20") == "192.168.1.20");
    for (const char* bad : {"localhost", "127.0.0.1 ", "256.0.0.1", "1.2.3", "1.2.3.4.5", "1..3.4", "::1", "0x7f.0.0.1",
                            "1.2.3.4a", "010.1.1.1", "1.2.3.04"})
    {
        INFO("valor " << bad);
        CHECK(oscBindAddress(9000, bad).empty());
    }
}

TEST_CASE("ws367 osc: with the override the product opens its input on loopback", "[control][osc][ws367]")
{
    const testing::ScopedOscLoopbackBind loopbackBind;
    OscEndpoint endpoint;
    REQUIRE(endpoint.open(0, "", 0).empty());
    REQUIRE(endpoint.inPort() != 0);
    endpoint.close();
    // Puerto fijo (el efímero recién cerrado): sólo es loopback gracias a la variable; un bloqueador en loopback choca.
    testing::UdpPortBlocker blocker;
    REQUIRE(blocker.port() != 0);
    CHECK_FALSE(endpoint.open(blocker.port(), "", 0).empty());
    CHECK(endpoint.lastFailure().kind == OscOpenFailure::Kind::InPortBusy);
}
