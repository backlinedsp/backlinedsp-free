// WS-037 (b): capturas sin ventana real del panel de emparejamiento de tablets (AppShell sobre el motor simulado).
// Guarda PNG con createComponentSnapshot: no roba el primer plano, no abre red ni dispositivos de audio y no simula
// entrada. El token que lleva el QR es de mentira (nunca el de un motor real). No forma parte de ctest; se lanza a
// mano:
//
//   backlinedsp-pairing-capture <directorio-de-salida>
//
// Además de las capturas escribe `qr-sample.png`: la matriz del QR de ejemplo a 8 px por módulo y con zona de silencio,
// para pasarla por un lector externo.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/QrCode.h"

#include <iostream>

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
constexpr const char* kFakeToken = "0123456789abcdef0123456789abcdef";

void save(const juce::Image& image, const juce::File& file)
{
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "guardado " << file.getFullPathName() << "\n";
}

void save(juce::Component& c, const juce::File& file)
{
    save(c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f), file);
}

std::unique_ptr<MockEngine> loadMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error))
        std::cerr << "no se pudo cargar el fixture: " << error << "\n";
    return engine;
}

NetworkInfo network(bool lan, std::vector<std::string> addresses)
{
    NetworkInfo n;
    n.lan = lan;
    n.port = 9470;
    n.addresses = std::move(addresses);
    return n;
}

void shoot(const juce::File& out, const juce::String& name, Density density, int w, int h, const NetworkInfo& net,
           bool withToken, bool revealToken, int chooseAddress = -1)
{
    auto engine = loadMock();
    if (!engine)
        return;
    engine->setNetwork(net);
    AppShellOptions options;
    options.density = density;
    options.animate = false;
    options.autoRefresh = false;
    AppShell shell(*engine, options);
    shell.setSize(w, h);
    if (withToken)
        shell.setPairingTokenProvider([] { return std::string(kFakeToken); });
    shell.onSetLan = [](bool) { return CommandResult::Ok; };
    shell.refresh(0);
    shell.openPairing();
    if (chooseAddress >= 0 && shell.pairing().addressButton(static_cast<std::size_t>(chooseAddress)) != nullptr)
        shell.pairing().addressButton(static_cast<std::size_t>(chooseAddress))->onClick();
    if (revealToken)
        shell.pairing().tokenButton().onClick();
    save(shell, out.getChildFile(name));
}

/// El QR de ejemplo como imagen limpia (módulos de 8 px y zona de silencio de 4 módulos) para un lector externo.
void saveQrSample(const juce::File& out)
{
    const auto url = std::string("http://192.168.1.20:9470/?token=") + kFakeToken;
    const auto qr = encodeQr(url);
    if (!qr)
        return;
    constexpr int px = 8;
    constexpr int quiet = 4;
    const int side = (qr->size + 2 * quiet) * px;
    juce::Image image(juce::Image::RGB, side, side, true);
    juce::Graphics g(image);
    g.fillAll(juce::Colours::white);
    g.setColour(juce::Colours::black);
    for (int y = 0; y < qr->size; ++y)
        for (int x = 0; x < qr->size; ++x)
            if (qr->dark(x, y))
                g.fillRect((x + quiet) * px, (y + quiet) * px, px, px);
    save(image, out.getChildFile("qr-sample.png"));
    std::cout << "texto del QR de ejemplo: " << url << " (versión " << qr->version << ", máscara " << qr->mask << ")\n";
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-pairing-capture <directorio-de-salida>\n";
        return 2;
    }
    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile(argv[1]);

    shoot(out, "06-pairing-lan-off-normal-b.png", Density::Normal, 1280, 760, network(false, {"192.168.1.20"}), true,
          false);
    shoot(out, "06-pairing-qr-normal-b.png", Density::Normal, 1280, 760, network(true, {"192.168.1.20"}), true, false);
    shoot(out, "06-pairing-qr-tactil-b.png", Density::Touch, 1024, 768, network(true, {"192.168.1.20"}), true, false);
    shoot(out, "06-pairing-token-visible-normal-b.png", Density::Normal, 1280, 760, network(true, {"192.168.1.20"}),
          true, true);
    shoot(out, "06-pairing-two-addresses-tactil-b.png", Density::Touch, 1024, 768,
          network(true, {"172.28.80.1", "192.168.1.20"}), true, false);
    shoot(out, "06-pairing-no-token-normal-b.png", Density::Normal, 1280, 760, network(true, {"192.168.1.20"}), false,
          false);
    shoot(out, "06-pairing-no-network-normal-b.png", Density::Normal, 1280, 760, network(true, {}), true, false);
    shoot(out, "06-pairing-qr-small-tactil-b.png", Density::Touch, 820, 600, network(true, {"192.168.1.20"}), true,
          false);
    saveQrSample(out);
    return 0;
}
