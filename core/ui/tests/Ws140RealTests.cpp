// WS-140: demostración de uso real del formato único. RackView sobre ProtocolRackSource contra el motor REAL en proceso
// (audio simulado, sesión de prueba del motor): sin hardware, sin ventanas y sin entrada simulada del sistema. Registra
// con el prefijo [08] los textos que ve el usuario en Rack, Cadena y barra superior (tira, trim, envíos, latencias,
// tasa) y, con WS_140_OUT=<carpeta>, guarda PNG de las vistas (fuera del escritorio). Nombres de TEST_CASE sólo ASCII.

#include "Ws060aSupport.h"
#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h"
#include "backlinedsp/ui/rack/IoLogic.h"
#include "backlinedsp/ui/rack/RackLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h"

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
} // namespace

TEST_CASE("ws140 real: Rack and Chain on the real engine show the single number format", "[ws140][realengine]")
{
    const char* outEnv = std::getenv("WS_140_OUT");
    const std::string out = outEnv == nullptr ? std::string() : std::string(outEnv);
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    RackViewOptions options;
    options.animate = false;
    RackView view(rig.source, options);
    view.setSize(1366, 768);
    rig.waitFor([] { return false; }, std::chrono::milliseconds(300));
    const auto& st = rig.source.state();

    std::cout << "[08] --- Rack (motor real) ---\n";
    std::cout << "[08] barra superior: " << rateText(st) << " | " << latencyText(st) << "\n";
    for (const auto& c : st.channels)
    {
        std::cout << "[08] " << toString(c.id) << " \"" << c.name << "\": origen " << sourceCaption(c) << " | trim "
                  << trimText(c.gainDb) << " | " << patchSummaryText(c) << "\n";
        for (const auto& s : c.sends)
            std::cout << "[08]     envio: " << s.text << "\n";
        for (const auto& slot : c.slots)
            std::cout << "[08]     plugin " << slot.label << ": latencia " << formatMsValueText(slot.latencyMs) << "\n";
    }
    CHECK(rateText(st).find("kHz") != std::string::npos);
    CHECK(rateText(st).find('.') == std::string::npos);
    CHECK(latencyText(st).find('.') == std::string::npos);
    for (const auto& c : st.channels)
        CHECK(sourceCaption(c).rfind("In ", 0) == std::string::npos);
    savePng(view, out, "08-01-rack-motor-real.png");

    REQUIRE_FALSE(st.channels.empty());
    const auto channel = st.channels.front().id;
    view.showChain(true, channel);
    REQUIRE(view.chainVisible());
    rig.waitFor([] { return false; }, std::chrono::milliseconds(300));
    auto* chain = view.chainView();
    REQUIRE(chain != nullptr);
    std::cout << "[08] --- Cadena de " << toString(channel) << " (motor real) ---\n";
    const auto& cs = chain->state();
    std::cout << "[08] latencia total: " << latencyTextFor(cs, cs.totalLatencyMs) << "\n";
    for (const auto& n : cs.nodes)
        std::cout << "[08]     nodo \"" << n.label << "\": " << nodeMetaText(cs, n) << "\n";
    for (const auto& s : cs.sends)
        std::cout << "[08]     envio a " << s.destination << ": nivel " << gainText(s.gainDb) << "\n";
    for (const auto& n : cs.nodes)
        CHECK(nodeMetaText(cs, n).find('.') == std::string::npos);
    savePng(view, out, "08-02-cadena-motor-real.png");

    view.showChain(false);
    view.showMode(Mode::Channels);
    rig.waitFor([] { return false; }, std::chrono::milliseconds(300));
    std::cout << "[08] --- Dispositivo (motor real) ---\n";
    std::cout << "[08] tasa " << sampleRateText(st.sampleRate) << " | buffer "
              << bufferText(st.bufferSize, st.sampleRate) << " | latencia informada "
              << latencyMsText(st.io.reportedLatencyMs) << "\n";
    CHECK(latencyMsText(st.io.reportedLatencyMs).find('.') == std::string::npos);
    savePng(view, out, "08-03-canales-motor-real.png");
}
