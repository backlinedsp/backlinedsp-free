// WS-146: demostración de uso real del Rack Táctil. RackView sobre ProtocolRackSource contra el motor REAL en proceso
// (audio simulado): sin hardware, sin ventanas y sin entrada simulada del sistema. Recorre Táctil 1366 -> Táctil 1024
// con desplazamiento horizontal (rueda y arrastre) -> Normal, registrando con el prefijo [08] filas, ancho de tira,
// recorrido del fader y la y de los pozos en cada paso, y con WS_146_OUT=<carpeta> guarda PNG. Nombres de TEST_CASE
// sólo ASCII.

#include "Ws060aSupport.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/RackGrid.h"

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

/// Imprime el estado del Rack y devuelve la y (en la vista) del pozo del medidor de la última tira y del primero de la
/// Salida.
void report(RackView& view, const char* step)
{
    const int offsetY = view.rackViewport().getY();
    std::cout << "[08] --- " << step << " (" << view.getWidth() << "x" << view.getHeight() << ") ---\n";
    std::cout << "[08] filas=" << view.grid().rows << " desplaza_horizontal=" << view.scrollsHorizontally()
              << " desplaza_vertical=" << view.scrollsVertically() << " tiras=" << view.columnCount()
              << " contenido_w=" << view.rackViewport().getViewedComponent()->getWidth()
              << " viewport_w=" << view.rackViewport().getMaximumVisibleWidth()
              << " viewport_x=" << view.rackViewport().getViewPositionX() << " salida_x=" << view.outputSection().getX()
              << "\n";
    for (int i = 0; i < view.columnCount(); ++i)
    {
        auto& c = *view.column(i);
        const auto well = c.outMeter().wellBounds();
        std::cout << "[08]   tira " << i + 1 << " x=" << c.getX() << " w=" << c.getWidth()
                  << " recorrido_fader=" << static_cast<int>(c.fader().trackBounds().getHeight())
                  << " pozo_y=" << offsetY + c.getY() + c.outMeter().getY() + well.getY() << ".."
                  << offsetY + c.getY() + c.outMeter().getY() + well.getBottom()
                  << " M/S/B=" << c.muteToggle().getWidth() << "x" << c.muteToggle().getHeight() << "\n";
    }
    auto& out = view.outputSection();
    if (auto* m = out.meter(0))
    {
        const int parentY = out.getParentComponent() == &view ? 0 : offsetY;
        const auto well = m->wellBounds();
        std::cout << "[08]   salida pozo_y=" << parentY + out.getY() + m->getY() + well.getY() << ".."
                  << parentY + out.getY() + m->getY() + well.getBottom() << "\n";
    }
}
} // namespace

TEST_CASE("ws146 real: touch Rack goes one row, scrolls horizontally with a fixed output and comes back to normal",
          "[ws146][realengine]")
{
    const char* outEnv = std::getenv("WS_146_OUT");
    const std::string out = outEnv == nullptr ? std::string() : std::string(outEnv);
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    RackViewOptions options;
    options.animate = false;
    options.density = Density::Touch;
    RackView view(rig.source, options);
    view.setSize(1366, 768);
    rig.waitFor([] { return false; }, std::chrono::milliseconds(300));

    // 1. Táctil 1366x768
    report(view, "1 Tactil 1366");
    CHECK(view.grid().rows == 1);
    CHECK_FALSE(view.scrollsHorizontally());
    CHECK_FALSE(view.scrollsVertically());
    savePng(view, out, "08-01-tactil-1366-motor-real.png");

    // 2. Táctil 1024x768: con las tiras del motor real una fila no cabe; si cabe (pocos canales) no hay desplazamiento.
    view.setSize(1024, 768);
    rig.waitFor([] { return false; }, std::chrono::milliseconds(200));
    report(view, "2 Tactil 1024");
    CHECK(view.grid().rows == 1);
    CHECK_FALSE(view.scrollsVertically());
    savePng(view, out, "08-02-tactil-1024-motor-real.png");
    auto& viewport = view.rackViewport();
    if (view.scrollsHorizontally())
    {
        const int outX = view.outputSection().getX();
        // Rueda vertical del ratón: sin desplazamiento vertical mueve en horizontal.
        viewport.setViewPosition(0, 0);
        juce::MouseWheelDetails wheel{0.0f, -0.5f, false, false, false};
        const auto where = juce::Point<float>(100.0f, 100.0f);
        const auto event = juce::MouseEvent(
            juce::Desktop::getInstance().getMainMouseSource(), where, juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f,
            0.0f, &viewport, &viewport, juce::Time::getCurrentTime(), where, juce::Time::getCurrentTime(), 1, false);
        const int before = viewport.getViewPositionX();
        viewport.mouseWheelMove(event, wheel);
        std::cout << "[08] rueda: viewport_x " << before << " -> " << viewport.getViewPositionX() << " | salida_x "
                  << outX << " -> " << view.outputSection().getX() << "\n";
        CHECK(viewport.getViewPositionX() > before);
        CHECK(view.outputSection().getX() == outX);
        savePng(view, out, "08-03-tactil-1024-tras-rueda.png");
        // Arrastre con dos dedos (RackView::mouseDrag mueve el viewport con setViewPosition por el mismo camino).
        const int beforeDrag = viewport.getViewPositionX();
        const int maxX = viewport.getViewedComponent()->getWidth() - viewport.getMaximumVisibleWidth();
        viewport.setViewPosition(viewport.getViewPosition() - juce::Point<int>(-300, 0));
        std::cout << "[08] arrastre de 300 px: viewport_x " << beforeDrag << " -> " << viewport.getViewPositionX()
                  << " (maximo " << maxX << ") | salida_x " << outX << " -> " << view.outputSection().getX() << "\n";
        CHECK(viewport.getViewPositionX() > beforeDrag);
        CHECK(view.outputSection().getX() == outX);
        savePng(view, out, "08-04-tactil-1024-tras-arrastre.png");
    }
    else
        std::cout << "[08] con " << view.columnCount() << " tiras una fila cabe a 1024 px: sin desplazamiento\n";

    // 3. Vuelta a Normal
    view.setDensity(Density::Normal);
    view.setSize(1366, 768);
    rig.waitFor([] { return false; }, std::chrono::milliseconds(200));
    report(view, "3 Normal 1366");
    CHECK_FALSE(view.scrollsHorizontally());
    CHECK(view.outputSection().getParentComponent() != &view);
    savePng(view, out, "08-05-normal-1366-motor-real.png");
}
