// WS-037 (b): el panel de emparejamiento de tablets dentro de AppShell, sobre el motor simulado (sin ventanas reales,
// sin red, sin dispositivos de audio ni entrada simulada: las pulsaciones llaman a los mismos manejadores que un
// toque). Nombres de caso sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/QrCode.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

constexpr const char* kToken = "0f1e2d3c4b5a69788796a5b4c3d2e1f0";

std::unique_ptr<MockEngine> makeMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline",
                                 MockScenario::Demo, kReferenceLimits, engine, error));
    return engine;
}

AppShellOptions options(Density density = Density::Normal)
{
    AppShellOptions o;
    o.density = density;
    o.animate = false;
    o.autoRefresh = false;
    return o;
}

NetworkInfo openNetwork()
{
    NetworkInfo n;
    n.lan = true;
    n.port = 9470;
    n.addresses = {"192.168.1.20"};
    return n;
}

struct Rig
{
    std::unique_ptr<MockEngine> mock = makeMock();
    AppShell shell;
    int tokenReads = 0;
    std::vector<bool> lanRequests;

    explicit Rig(Density density = Density::Normal, int w = 1280, int h = 760) : shell(*mock, options(density))
    {
        shell.setSize(w, h);
        shell.setPairingTokenProvider(
            [this]
            {
                ++tokenReads;
                return std::string(kToken);
            });
        shell.onSetLan = [this](bool on)
        {
            lanRequests.push_back(on);
            return CommandResult::Ok;
        };
        shell.refresh(0);
    }
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws037b panel: the Tablet section of Settings opens it, Esc and Close dismiss it",
                 "[ws037b][panel]")
{
    Rig rig;
    CHECK_FALSE(rig.shell.pairingVisible());
    // WS-061: el botón "Ajustes" de la barra inferior abre Ajustes; el panel de WS-037 se abre desde su sección Tablet.
    rig.shell.rack().modeBar().settingsButton().onClick();
    REQUIRE(rig.shell.settingsVisible());
    CHECK_FALSE(rig.shell.pairingVisible());
    rig.shell.settings().setSection(SettingsSection::Tablet);
    REQUIRE(rig.shell.settings().pairingButton() != nullptr);
    rig.shell.settings().pairingButton()->onClick();
    REQUIRE(rig.shell.pairingVisible());
    CHECK(rig.shell.pairing().getBounds() == rig.shell.getLocalBounds());
    CHECK(rig.shell.pairing().box().getX() >= 0);
    CHECK(rig.shell.pairing().box().getRight() <= rig.shell.getWidth());
    CHECK(rig.shell.pairing().box().getBottom() <= rig.shell.getHeight());

    CHECK(rig.shell.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(rig.shell.pairingVisible());
    CHECK(rig.shell.settingsVisible()); // Esc cierra sólo la capa de arriba: Ajustes sigue debajo

    rig.shell.openPairing();
    REQUIRE(rig.shell.pairingVisible());
    rig.shell.pairing().closeButton().onClick();
    CHECK_FALSE(rig.shell.pairingVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws037b panel: the command palette offers it too", "[ws037b][panel]")
{
    Rig rig;
    rig.shell.openPalette();
    rig.shell.palette().setQuery("tablet");
    REQUIRE(rig.shell.palette().results().size() == 1);
    CHECK(rig.shell.palette().results()[0].action == PaletteAction::PairTablet);
    CHECK(rig.shell.palette().runSelected());
    CHECK(rig.shell.pairingVisible());
    CHECK_FALSE(rig.shell.paletteVisible());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws037b panel: with the LAN closed it only offers the switch and asks the source to open it",
                 "[ws037b][panel]")
{
    Rig rig;
    rig.shell.openPairing();
    const auto& view = rig.shell.pairing().view();
    CHECK(view.phase == PairingPhase::LanOff);
    CHECK_FALSE(rig.shell.pairing().qr().has_value());
    CHECK_FALSE(rig.shell.pairing().tokenButton().isVisible());

    rig.shell.pairing().toggleButton().onClick();
    REQUIRE(rig.lanRequests.size() == 1);
    CHECK(rig.lanRequests[0] == true);
    CHECK(rig.shell.noticeVisible()); // "Abriendo la red local..."
    CHECK(rig.shell.noticeText().contains("red local"));
}

TEST_CASE_METHOD(JuceFixture,
                 "ws037b panel: with the LAN open it draws the QR of the pairing URL and keeps the token hidden",
                 "[ws037b][panel]")
{
    Rig rig;
    rig.mock->setNetwork(openNetwork());
    rig.shell.openPairing();
    auto& panel = rig.shell.pairing();
    REQUIRE(panel.view().phase == PairingPhase::Ready);
    REQUIRE(panel.qr().has_value());

    const std::string expected = std::string("http://192.168.1.20:9470/?token=") + kToken;
    const auto reference = encodeQr(expected);
    REQUIRE(reference.has_value());
    CHECK(panel.qr()->modules == reference->modules); // el QR que se dibuja es el de la URL con token
    CHECK(panel.view().url == "http://192.168.1.20:9470/");
    CHECK(panel.view().tokenText.empty());
    CHECK(panel.qrArea().getWidth() >= 140);
    CHECK(panel.box().contains(panel.qrArea()));
    CHECK(panel.box().contains(panel.urlArea()));

    // Mostrar y ocultar el token.
    REQUIRE(panel.tokenButton().isVisible());
    panel.tokenButton().onClick();
    CHECK(panel.view().tokenText == kToken);
    panel.tokenButton().onClick();
    CHECK(panel.view().tokenText.empty());

    // Con la LAN abierta el interruptor la cierra.
    panel.toggleButton().onClick();
    REQUIRE(rig.lanRequests.size() == 1);
    CHECK(rig.lanRequests[0] == false);
}

TEST_CASE_METHOD(JuceFixture, "ws037b panel: closing forgets the token and reopening reads it again", "[ws037b][panel]")
{
    Rig rig;
    rig.mock->setNetwork(openNetwork());
    rig.shell.openPairing();
    const int firstReads = rig.tokenReads;
    CHECK(firstReads >= 1);
    rig.shell.pairing().tokenButton().onClick(); // se muestra el token
    rig.shell.closePairing();
    rig.shell.openPairing();
    CHECK(rig.tokenReads > firstReads);
    CHECK(rig.shell.pairing().view().tokenText.empty()); // reabrir vuelve a ocultarlo
}

TEST_CASE_METHOD(JuceFixture, "ws037b panel: several addresses give a button each and choosing one changes the URL",
                 "[ws037b][panel]")
{
    Rig rig;
    auto network = openNetwork();
    network.addresses = {"10.0.0.7", "192.168.1.20"};
    rig.mock->setNetwork(network);
    rig.shell.openPairing();
    auto& panel = rig.shell.pairing();
    REQUIRE(panel.addressButton(0) != nullptr);
    REQUIRE(panel.addressButton(1) != nullptr);
    CHECK(panel.view().url == "http://10.0.0.7:9470/"); // privadas primero, en el orden que dio el motor
    panel.addressButton(1)->onClick();
    CHECK(panel.view().url == "http://192.168.1.20:9470/");
    CHECK(panel.qr()->modules == encodeQr(std::string("http://192.168.1.20:9470/?token=") + kToken)->modules);
}

TEST_CASE_METHOD(JuceFixture, "ws037b panel: without a token provider there is a URL and no QR", "[ws037b][panel]")
{
    auto mock = makeMock();
    mock->setNetwork(openNetwork());
    AppShell shell(*mock, options());
    shell.setSize(1280, 760);
    shell.refresh(0);
    shell.openPairing();
    CHECK(shell.pairing().view().phase == PairingPhase::NoToken);
    CHECK_FALSE(shell.pairing().qr().has_value());
    CHECK(shell.pairing().view().url == "http://192.168.1.20:9470/");
    // Sin onSetLan (demo con motor simulado) el interruptor avisa y no hace nada.
    shell.pairing().toggleButton().onClick();
    CHECK(shell.noticeVisible());
    CHECK(shell.noticeText().contains("no est"));
}

TEST_CASE_METHOD(JuceFixture, "ws037b panel: it takes the keyboard while open and every control is a touch target",
                 "[ws037b][panel]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        Rig rig(density, 1024, 768);
        auto network = openNetwork();
        network.addresses = {"10.0.0.7", "192.168.1.20", "172.20.0.1"};
        rig.mock->setNetwork(network);
        rig.shell.openPairing();
        auto& panel = rig.shell.pairing();
        const int target = minTouchTarget(density);
        INFO(densityName(density));
        for (auto* button : {&panel.toggleButton(), &panel.closeButton(), &panel.tokenButton()})
        {
            CHECK(button->getHeight() >= target);
            CHECK(button->getWidth() >= target);
            CHECK(panel.box().contains(button->getBounds()));
        }
        for (std::size_t i = 0; i < 3; ++i)
        {
            REQUIRE(panel.addressButton(i) != nullptr);
            CHECK(panel.addressButton(i)->getHeight() >= target);
            CHECK(panel.box().contains(panel.addressButton(i)->getBounds()));
        }
        CHECK(panel.box().getBottom() <= rig.shell.getHeight());
        // Una tecla de los atajos de la app no se cuela por debajo del panel.
        CHECK(rig.shell.keyPressed(juce::KeyPress('1')));
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws037b panel: a small window still fits the box and shrinks the QR instead of overflowing",
                 "[ws037b][panel]")
{
    Rig rig(Density::Touch, 820, 600);
    rig.mock->setNetwork(openNetwork());
    rig.shell.openPairing();
    auto& panel = rig.shell.pairing();
    REQUIRE(panel.qr().has_value());
    CHECK(panel.box().getY() >= 0);
    CHECK(panel.box().getBottom() <= rig.shell.getHeight());
    CHECK(panel.box().getWidth() <= rig.shell.getWidth());
    CHECK(panel.qrArea().getWidth() >= 140);
}

TEST_CASE_METHOD(JuceFixture, "ws037b panel: it cannot open before the engine state exists", "[ws037b][panel]")
{
    auto mock = makeMock();
    AppShell shell(*mock, options());
    shell.setSize(1280, 760);
    ShellInputs inputs{ConnectionStatus::Reconnecting, false, {}};
    shell.setInputsProvider([&] { return inputs; });
    shell.refresh(0);
    shell.openPairing();
    CHECK_FALSE(shell.pairingVisible());
}
