// WS-037 (b): lógica pura del panel de emparejamiento de tablets. Sin JUCE ni ventanas. Nombres de caso sólo ASCII.

#include "backlinedsp/ui/rack/PairingLogic.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp::ui;

namespace
{
constexpr const char* kToken = "0f1e2d3c4b5a69788796a5b4c3d2e1f0";

PairingInputs open()
{
    PairingInputs in;
    in.lan = true;
    in.port = 9470;
    in.addresses = {"192.168.1.20"};
    in.token = kToken;
    in.remotesUsed = 0;
    in.remotesMax = 1;
    return in;
}
} // namespace

TEST_CASE("ws037b pairing: addresses are validated, deduplicated and private networks come first", "[ws037b][pairing]")
{
    const auto ordered = orderAddresses({"172.28.80.1", "8.8.4.4", "192.168.1.20", "192.168.1.20", "10.0.0.7",
                                         "no es ip", "300.1.1.1", "1.2.3", "1.2.3.4.5", ""});
    REQUIRE(ordered.size() == 4);
    CHECK(ordered[0] == "172.28.80.1"); // privadas primero, en el orden que dio el motor
    CHECK(ordered[1] == "192.168.1.20");
    CHECK(ordered[2] == "10.0.0.7");
    CHECK(ordered[3] == "8.8.4.4");
    CHECK(orderAddresses({}).empty());
    CHECK(orderAddresses({"172.15.0.1", "172.16.0.1"}).front() == "172.16.0.1");
}

TEST_CASE("ws037b pairing: the URL has host, port and an encoded token", "[ws037b][pairing]")
{
    CHECK(buildPairingUrl("192.168.1.20", 9470) == "http://192.168.1.20:9470/");
    CHECK(buildPairingUrl("192.168.1.20", 9470, kToken) == std::string("http://192.168.1.20:9470/?token=") + kToken);
    CHECK(buildPairingUrl("192.168.1.20", 9470, "a b&c=d/\xC3\xB1") ==
          "http://192.168.1.20:9470/?token=a%20b%26c%3Dd%2F%C3%B1");
    CHECK(buildPairingUrl("", 9470).empty());
    CHECK(buildPairingUrl("192.168.1.20", 0).empty());
}

TEST_CASE("ws037b pairing: with the LAN closed there is a switch and an explanation but no address or QR",
          "[ws037b][pairing]")
{
    PairingInputs in = open();
    in.lan = false;
    const auto view = describePairing(in);
    CHECK(view.phase == PairingPhase::LanOff);
    CHECK_FALSE(view.toggleOn);
    CHECK(view.toggleEnabled);
    CHECK(view.toggleLabel == "Permitir tablets en la red local");
    CHECK(view.url.empty());
    CHECK(view.qrPayload.empty());
    CHECK(view.tokenButtonLabel.empty());
    CHECK(view.detail.find("reconectan solas") != std::string::npos); // avisa del corte
    CHECK(view.warning.empty());
}

TEST_CASE("ws037b pairing: with the LAN open the QR carries the token and the visible text never does",
          "[ws037b][pairing]")
{
    const auto view = describePairing(open());
    CHECK(view.phase == PairingPhase::Ready);
    CHECK(view.toggleOn);
    CHECK(view.url == "http://192.168.1.20:9470/");
    CHECK(view.qrPayload == std::string("http://192.168.1.20:9470/?token=") + kToken);
    CHECK(view.tokenText.empty());
    CHECK(view.tokenButtonLabel == "Mostrar token");
    for (const auto* text : {&view.status, &view.detail, &view.warning, &view.url, &view.note, &view.remotesText})
        CHECK(text->find(kToken) == std::string::npos);
    CHECK(view.warning.find("llave de acceso") != std::string::npos);
    CHECK(view.remotesText == "Remotos conectados: 0 de 1");
}

TEST_CASE("ws037b pairing: the token is shown only when asked", "[ws037b][pairing]")
{
    PairingInputs in = open();
    in.revealToken = true;
    const auto view = describePairing(in);
    CHECK(view.tokenText == kToken);
    CHECK(view.tokenButtonLabel == "Ocultar token");
}

TEST_CASE("ws037b pairing: several addresses can be chosen and a wrong index is clamped", "[ws037b][pairing]")
{
    PairingInputs in = open();
    in.addresses = {"8.8.4.4", "192.168.1.20", "10.0.0.7"};
    auto view = describePairing(in);
    REQUIRE(view.addresses.size() == 3);
    CHECK(view.addresses[0] == "192.168.1.20");
    CHECK(view.url == "http://192.168.1.20:9470/");
    CHECK(view.detail.find("prueba con otra") != std::string::npos);

    in.selected = 2;
    view = describePairing(in);
    CHECK(view.url == "http://8.8.4.4:9470/");
    CHECK(view.qrPayload.find("http://8.8.4.4:9470/?token=") == 0);

    in.selected = 99;
    view = describePairing(in);
    CHECK(view.selected == 2);
}

TEST_CASE("ws037b pairing: no network, no port and no token degrade without a QR", "[ws037b][pairing]")
{
    PairingInputs in = open();
    in.addresses.clear();
    CHECK(describePairing(in).phase == PairingPhase::NoNetwork);
    CHECK(describePairing(in).qrPayload.empty());

    in = open();
    in.port = 0;
    CHECK(describePairing(in).phase == PairingPhase::NoNetwork);

    in = open();
    in.token.clear();
    const auto view = describePairing(in);
    CHECK(view.phase == PairingPhase::NoToken);
    CHECK(view.url == "http://192.168.1.20:9470/"); // sigue la dirección, a mano
    CHECK(view.qrPayload.empty());
    CHECK(view.tokenButtonLabel.empty());
    CHECK(view.detail.find("engine.json") != std::string::npos);
}

TEST_CASE("ws037b pairing: without a link the switch is disabled and nothing is shown", "[ws037b][pairing]")
{
    PairingInputs in = open();
    in.linked = false;
    const auto view = describePairing(in);
    CHECK(view.phase == PairingPhase::Unlinked);
    CHECK_FALSE(view.toggleEnabled);
    CHECK(view.qrPayload.empty());
    CHECK(view.url.empty());
}

TEST_CASE("ws037b pairing: the remote count handles an unlimited edition", "[ws037b][pairing]")
{
    PairingInputs in = open();
    in.remotesMax = -1;
    in.remotesUsed = 3;
    CHECK(describePairing(in).remotesText == "Remotos conectados: 3");
}

TEST_CASE("ws037b pairing: the same inputs always give the same view", "[ws037b][pairing]")
{
    CHECK(describePairing(open()) == describePairing(open()));
    PairingInputs other = open();
    other.revealToken = true;
    CHECK_FALSE(describePairing(open()) == describePairing(other));
}
