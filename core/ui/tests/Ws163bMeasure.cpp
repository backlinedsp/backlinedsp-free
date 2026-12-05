// WS-163 (b): coste del repintado al mover el fader de un envío (aviso de WS-162: `SendLine` creció y refresca la
// columna del emisor). 8 canales y 4 buses con MockEngine, una Cadena abierta en el canal 1 con sus 4 envíos. Mide, por
// cada cambio de nivel de un envío:
//   - `chain->refresh()` a solas (la Cadena relee el grafo y, desde la parte b, la columna «Salida y envíos»);
//   - la orden completa `setSendLevel` (el motor simulado avisa, el Rack actualiza sus columnas y refresca la Cadena).
// Sin ventana de escritorio, sin dispositivo y sin entrada simulada. Uso: backlinedsp-ws163b-measure [iteraciones].
// No es un test: se lanza a mano.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <memory>
#include <numeric>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

namespace
{
SessionModel bigSession()
{
    SessionModel s;
    s.name = "Medida";
    s.audio.sampleRate = 48000.0;
    std::uint32_t plugin = 1;
    for (std::uint32_t i = 1; i <= 8; ++i)
    {
        const std::string name = "Canal " + std::to_string(i);
        auto c = makeChannel(i, name.c_str(), static_cast<int>(i), static_cast<int>(i));
        for (int k = 0; k < 2; ++k)
        {
            const std::string label = "Plugin " + std::to_string(plugin);
            s.plugins.push_back(makePlugin(plugin, label.c_str()));
            c.chain.push_back(PluginId{plugin});
            ++plugin;
        }
        s.channels.push_back(c);
    }
    for (std::uint32_t i = 9; i <= 12; ++i)
    {
        const std::string name = "Bus " + std::to_string(i - 8);
        auto b = makeChannel(i, name.c_str(), 0, 1);
        b.kind = ChannelKind::Bus;
        s.channels.push_back(b);
    }
    s.nextId.ch = 13;
    s.nextId.pl = plugin;
    return s;
}

struct Stats
{
    double mean = 0.0, median = 0.0, p95 = 0.0, max = 0.0;
};

Stats stats(std::vector<double> v)
{
    std::sort(v.begin(), v.end());
    Stats s;
    s.mean = std::accumulate(v.begin(), v.end(), 0.0) / static_cast<double>(v.size());
    s.median = v[v.size() / 2];
    s.p95 = v[static_cast<std::size_t>(static_cast<double>(v.size()) * 0.95)];
    s.max = v.back();
    return s;
}

void print(const char* label, const Stats& s)
{
    std::cout << label << ": media " << s.mean << " ms, mediana " << s.median << " ms, p95 " << s.p95 << " ms, max "
              << s.max << " ms\n";
}

double msSince(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const int iterations = argc > 1 ? std::max(10, std::atoi(argv[1])) : 300;
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();

    for (const auto density : {Density::Normal, Density::Touch})
    {
        MockEngine engine(bigSession(), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = density;
        options.animate = false;
        options.theme = ThemeMode::Dark;
        RackView rack(engine, options);
        rack.setSize(1920, 1080);
        rack.setVisible(true); // sin ventana: sólo la marca
        rack.showMode(Mode::Chain);
        auto* chain = rack.chainView();
        chain->setChannel(ch(1));
        for (std::uint32_t bus = 9; bus <= 12; ++bus)
            engine.addSend(ch(1), SendTarget::toBus(ch(bus)), false, -20.0f, false);
        chain->refresh();

        std::vector<NodeId> sends; // copia: `state()` se reconstruye con cada orden
        for (const auto& s : engine.state().channels.front().sends)
            sends.push_back(s.id);
        if (sends.size() != 4)
        {
            std::cerr << "se esperaban 4 envios y hay " << sends.size() << "\n";
            return 3;
        }
        // Calentamiento: la primera vez carga fuentes y caches.
        for (int i = 0; i < 20; ++i)
            chain->refresh();

        std::vector<double> refreshOnly, fullCommand;
        for (int i = 0; i < iterations; ++i)
        {
            const float level = -30.0f + static_cast<float>(i % 20); // siempre distinto del anterior
            const auto t0 = std::chrono::steady_clock::now();
            const auto r = engine.setSendLevel(ch(1), sends[static_cast<std::size_t>(i % 4)], level, false);
            fullCommand.push_back(msSince(t0));
            if (r != CommandResult::Ok && r != CommandResult::NoChange)
            {
                std::cerr << "setSendLevel fallo\n";
                return 3;
            }
            const auto t1 = std::chrono::steady_clock::now();
            chain->refresh();
            refreshOnly.push_back(msSince(t1));
        }
        std::cout << "== " << (density == Density::Touch ? "Tactil" : "Normal") << " 1920x1080, 8 canales y 4 buses, "
                  << iterations << " cambios de nivel\n";
        print("  orden completa (motor simulado + Rack + Cadena)", stats(fullCommand));
        print("  chain->refresh() a solas                       ", stats(refreshOnly));
    }
    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    return desktopAfter == desktopBefore ? 0 : 4;
}
