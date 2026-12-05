// WS-142: demostración de uso real de la vista Cadena con el lenguaje v3. RackView sobre ProtocolRackSource contra el
// motor REAL en proceso (audio simulado, sesión de prueba del motor): sin hardware, sin ventanas y sin entrada simulada
// del sistema. Registra con el prefijo [08] el título, las herramientas, la banda y el inspector, ejecuta acciones por
// las mismas funciones que un toque (canal siguiente, suma, zoom, ajustar) y, con WS_142_OUT=<carpeta>, guarda PNG
// fuera del escritorio. Nombres de TEST_CASE sólo ASCII.

#include "Ws060aSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws060a;

namespace
{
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

void logBand(ChainView& chain)
{
    std::cout << "[08] titulo=\"" << chain.titleString().toStdString() << "\" banda=" << chain.bandsHeight()
              << " px; titulo_w=" << chain.titleBounds().getWidth() << " ruta_w=" << chain.infoBounds().getWidth()
              << "\n";
    for (auto* b : {&chain.previousButton(), &chain.nextButton(), &chain.addPluginButton(), &chain.fitButton(),
                    &chain.toLinearButton(), &chain.removeChannelButton(), &chain.zoomOutButton(),
                    &chain.zoomInButton(), &chain.helpButton()})
        if (b->isVisible())
            std::cout << "[08]     boton " << b->getWidth() << "x" << b->getHeight() << " texto=\""
                      << b->text().toStdString() << "\"\n";
}
} // namespace

TEST_CASE("ws142 real: the Chain view on the real engine speaks the v3 language", "[ws142][realengine]")
{
    const char* outEnv = std::getenv("WS_142_OUT");
    const std::string out = outEnv == nullptr ? std::string() : std::string(outEnv);
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    RackViewOptions options;
    options.animate = false;
    RackView view(rig.source, options);
    view.setSize(1366, 648);
    rig.waitFor([] { return false; }, std::chrono::milliseconds(300));
    const auto& st = rig.source.state();
    REQUIRE_FALSE(st.channels.empty());

    view.showChain(true, st.channels.front().id);
    REQUIRE(view.chainVisible());
    rig.waitFor([] { return false; }, std::chrono::milliseconds(300));
    auto* chain = view.chainView();
    REQUIRE(chain != nullptr);

    std::cout << "[08] --- Cadena de " << toString(st.channels.front().id) << " (motor real) ---\n";
    logBand(*chain);
    CHECK(chain->titleString().startsWith("1 "));
    CHECK_FALSE(chain->titleString().contains("ch1"));
    CHECK_FALSE(chain->titleString().contains("grafo"));
    const auto m = metricsFor(Density::Normal);
    CHECK(chain->bandsHeight() == m.controlHeight + 2 * m.gap);
    CHECK(chain->bandsHeight() + 2 * (m.controlHeight + 2 * m.gap) <= 180);
    CHECK_FALSE(chain->closeButton().isVisible()); // sin botón «Rack»: la franja de modos navega
    CHECK_FALSE(chain->statusBounds().isEmpty());  // línea de estado fija del lienzo
    for (auto* b :
         {&chain->previousButton(), &chain->nextButton(), &chain->addPluginButton(), &chain->fitButton(),
          &chain->removeChannelButton(), &chain->zoomOutButton(), &chain->zoomInButton(), &chain->helpButton()})
    {
        CHECK(b->getHeight() >= m.controlHeight);
        CHECK(b->getWidth() >= m.controlHeight);
    }
    savePng(view, out, "08-01-cadena-motor-real.png");

    // Uso: canal siguiente (flecha ›), añadir una suma, acercar y ajustar.
    const auto before = chain->state().channel;
    chain->nextButton().onClick();
    rig.waitFor([] { return false; }, std::chrono::milliseconds(300));
    std::cout << "[08] tras ›: titulo=\"" << chain->titleString().toStdString() << "\"\n";
    if (st.channels.size() > 1)
    {
        CHECK(chain->state().channel != before);
        CHECK(chain->titleString().startsWith("2 "));
    }
    chain->previousButton().onClick();
    rig.waitFor([] { return false; }, std::chrono::milliseconds(300));
    CHECK(chain->state().channel == before);

    chain->zoomInButton().onClick();
    chain->fitButton().onClick();
    std::cout << "[08] zoom tras acercar y ajustar: " << chain->zoomBounds().getWidth() << " px de ancho de etiqueta\n";
    chain->helpButton().onClick();
    CHECK(chain->helpSheetOpen());
    savePng(view, out, "08-02-cadena-ayuda-motor-real.png");
    chain->closeHelpSheet();

    // Inspector: nodo seleccionado.
    for (const auto& n : chain->state().nodes)
        if (n.kind == ChainNodeKind::Plugin)
        {
            chain->selectNode(n.id);
            break;
        }
    for (const auto& line : chain->sidePanel().lineTexts())
        std::cout << "[08]     inspector: " << line.toStdString() << "\n";
    savePng(view, out, "08-03-cadena-inspector-motor-real.png");

    // Táctil, ventana completa 1366x768 (sólo offscreen): cromo real = barra superior + modos + banda de la Cadena.
    RackViewOptions touchOptions;
    touchOptions.animate = false;
    touchOptions.density = Density::Touch;
    RackView touchView(rig.source, touchOptions);
    touchView.setSize(1366, 768);
    touchView.showChain(true, st.channels.front().id);
    rig.waitFor([] { return false; }, std::chrono::milliseconds(300));
    auto* touchChain = touchView.chainView();
    REQUIRE(touchChain != nullptr);
    const int chromeTouch = touchChain->getY() + touchChain->bandsHeight();
    std::cout << "[08] --- Tactil 1366x768 --- cadena y=" << touchChain->getY()
              << " banda=" << touchChain->bandsHeight() << " cromo total=" << chromeTouch << " px" << std::endl;
    CHECK(chromeTouch == 216);
    CHECK_FALSE(touchChain->closeButton().isVisible());
    for (auto* b : {&touchChain->previousButton(), &touchChain->nextButton(), &touchChain->addPluginButton(),
                    &touchChain->removeChannelButton(), &touchChain->helpButton()})
    {
        CHECK(b->getHeight() >= 56);
        CHECK(b->getWidth() >= 56);
    }
    savePng(touchView, out, "08-04-cadena-tactil-motor-real.png");
}
