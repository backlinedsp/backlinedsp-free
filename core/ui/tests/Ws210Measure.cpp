// WS-210: medidas del botón «Miniaturas» de la Cadena, sin ventana. (1) Cuántas ramas en paralelo caben sin desplazar
// el lienzo a 1366 x 768 y 1920 x 1080, en Normal y Táctil, a 100, 125 y 150 %, con el botón apagado y encendido. (2)
// El coste de `ChainView::refresh()` con 8 plugins con miniatura, con el botón apagado y encendido. Uso:
// backlinedsp-ws210-measure. No es un test: se lanza a mano.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <chrono>
#include <iomanip>
#include <iostream>
#include <memory>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

namespace
{
/// Un canal con `branches` ramas en paralelo (entrada -> plugin n -> fin de canal), cada plugin en su fila.
ChainState branchesState(int branches)
{
    using K = ChainNodeKind;
    ChainState st;
    st.valid = true;
    st.channel = ch(2);
    st.freeForm = true;
    const auto node = [](NodeId id, K kind, const char* label, int col, int row)
    {
        ChainNodeView n;
        n.id = id;
        n.kind = kind;
        n.label = label;
        n.column = col;
        n.row = row;
        return n;
    };
    st.nodes.push_back(node(inNode(2), K::Input, "Entrada", 0, 0));
    for (int i = 0; i < branches; ++i)
    {
        const auto id = static_cast<std::uint32_t>(10 + i);
        auto n = node(plNode(id), K::Plugin, "Plugin", 1, i);
        n.plugin = pl(id);
        st.nodes.push_back(n);
        st.edges.push_back({inNode(2), plNode(id), InputPort::Main, false, 0.0f, 0.0f});
        st.edges.push_back({plNode(id), preNode(2), InputPort::Main, false, 0.0f, 0.0f});
    }
    auto pre = node(preNode(2), K::Pre, "Fader", 2, 0);
    pre.inputs = branches;
    st.nodes.push_back(pre);
    st.columnCount = 3;
    st.rowCount = branches;
    return st;
}

/// Cuántas ramas caben sin desplazar: la mayor N con el alto del lienzo <= `available`.
int branchesThatFit(Density density, double zoom, bool tall, int available)
{
    int best = 0;
    for (int n = 1; n <= 40; ++n)
        if (computeChainGeometry(branchesState(n), density, zoom, tall).height <= available)
            best = n;
    return best;
}

/// Ocho canales de 8 plugins en paralelo con miniatura publicada (canal 2 del rig).
SessionModel session8()
{
    SessionModel s;
    s.name = "Medida";
    s.audio.sampleRate = 48000.0;
    ChannelModel c = makeChannel(2, "Ocho", 1, 1);
    for (std::uint32_t n = 20; n < 28; ++n)
    {
        c.chain.push_back(PluginId{n});
        c.routing.push_back(link(epIn(), epPlugin(n)));
        c.routing.push_back(link(epPlugin(n), epPre()));
        s.plugins.push_back(makePlugin(n, "Plugin"));
    }
    s.channels.push_back(makeChannel(1, "Voz", 1, 1));
    s.channels.push_back(c);
    s.nextId.ch = 3;
    s.nextId.pl = 28;
    return s;
}

struct Rig
{
    Rig(Density d, int width, int height)
    {
        engine = std::make_unique<MockEngine>(session8(), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(width, height);
        rack->setVisible(true);
        rack->showMode(Mode::Chain);
        chain = rack->chainView();
        chain->setChannel(ch(2));
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    ChainView* chain = nullptr;
};

double microseconds(std::chrono::steady_clock::duration d)
{
    return std::chrono::duration<double, std::micro>(d).count();
}
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI init;

    std::cout
        << "== 1. Ramas en paralelo que caben sin desplazar el lienzo (alto del lienzo <= alto visible - línea de "
           "estado)\n";
    std::cout << "pantalla   densidad  alto visible  zoom   apagado  encendido\n";
    for (const auto [w, h] : {std::pair{1366, 768}, std::pair{1920, 1080}})
        for (const auto density : {Density::Normal, Density::Touch})
        {
            Rig rig(density, w, h);
            auto* viewport = rig.chain->canvas().findParentComponentOfClass<juce::Viewport>();
            const int view = viewport != nullptr ? viewport->getMaximumVisibleHeight() : 0;
            const int reserve = rig.chain->statusBounds().isEmpty() ? 0 : rig.chain->statusBounds().getHeight() + 12;
            for (const double zoom : kZoomLevels)
            {
                const int available = view - reserve;
                const int off = branchesThatFit(density, zoom, false, available);
                const int on = branchesThatFit(density, zoom, true, available);
                std::cout << std::setw(4) << w << "x" << std::left << std::setw(5) << h << std::right << "  "
                          << std::setw(8) << (density == Density::Touch ? "Tactil" : "Normal") << "  " << std::setw(12)
                          << available << "  " << std::setw(4) << static_cast<int>(zoom * 100) << "%  " << std::setw(7)
                          << off << "  " << std::setw(9) << on << "\n";
            }
        }

    std::cout << "\n== 2. Coste de ChainView::refresh() con 8 plugins con miniatura publicada (canal de 8 ramas)\n";
    constexpr int kIterations = 400;
    for (const auto density : {Density::Normal, Density::Touch})
    {
        Rig rig(density, density == Density::Touch ? 1280 : 1366, 768);
        for (std::uint32_t n = 20; n < 28; ++n)
            rig.engine->setThumbnail(pl(n), true);
        rig.chain->refresh();
        // Apagado (Ajustes en Sí): el camino de antes sin pintar nada.
        rig.chain->refresh();
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kIterations; ++i)
            rig.chain->refresh();
        const double off = microseconds(std::chrono::steady_clock::now() - t0) / kIterations;
        // Encender: la primera vez se piden y decodifican las visibles.
        t0 = std::chrono::steady_clock::now();
        rig.chain->thumbnailsButton().onClick();
        const double firstOn = microseconds(std::chrono::steady_clock::now() - t0);
        const int requestsOn = rig.engine->thumbnailRequestCount();
        t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kIterations; ++i)
            rig.chain->refresh();
        const double on = microseconds(std::chrono::steady_clock::now() - t0) / kIterations;
        // Los toques siguientes (apagar, encender, apagar, encender): sin peticiones nuevas, sólo geometría y
        // repintado.
        double toggles[4] = {};
        for (auto& t : toggles)
        {
            t0 = std::chrono::steady_clock::now();
            rig.chain->thumbnailsButton().onClick();
            t = microseconds(std::chrono::steady_clock::now() - t0);
        }
        // El trabajo extra que hacía el `syncThumbnails` de antes en CADA refresh con la preferencia en Sí (el botón no
        // existía): por plugin con miniatura, consultar el payload y la caché de imágenes. Se mide aparte porque el
        // binario anterior no está disponible en este árbol: antes ~= apagado + esto.
        ThumbnailCache cache;
        const auto warm = [&]
        {
            for (std::uint32_t n = 20; n < 28; ++n)
                (void)cache.imageFor(pl(n), rig.engine->thumbnailPayload(pl(n)));
        };
        warm(); // decodifica lo que haya (las visibles ya se pidieron al encender)
        t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kIterations; ++i)
            warm();
        const double oldExtra = microseconds(std::chrono::steady_clock::now() - t0) / kIterations;
        std::cout << (density == Density::Touch ? "Tactil" : "Normal") << ": refresh apagado " << std::fixed
                  << std::setprecision(1) << off << " us, encendido " << on
                  << " us (peticiones al encender: " << requestsOn << ", pulsar el botón por primera vez " << firstOn
                  << " us, " << rig.engine->thumbnailRequestCount() - requestsOn << " peticiones más en " << kIterations
                  << " refresh)\n";
        std::cout << "        toques siguientes (apagar, encender, apagar, encender): " << toggles[0] << ", "
                  << toggles[1] << ", " << toggles[2] << ", " << toggles[3] << " us\n";
        std::cout << "        trabajo de miniaturas del refresh de antes (consulta de la caché de 8 plugins): +"
                  << oldExtra << " us, o sea antes ~= " << off + oldExtra << " us\n";
    }
    std::cout << "\n== 3. El primer toque en el botón, con y sin miniaturas publicadas (coste de la primera vez en el "
                 "proceso)\n";
    for (const bool published : {false, true})
    {
        Rig rig(Density::Normal, 1366, 768);
        if (published)
            for (std::uint32_t n = 20; n < 28; ++n)
                rig.engine->setThumbnail(pl(n), true);
        rig.chain->refresh();
        auto t0 = std::chrono::steady_clock::now();
        if (published)
        {
            // El primer `juce::Image` del proceso (lo que decodifica la caché): ¿es ahí donde está la primera vez?
            const auto ts = std::chrono::steady_clock::now();
            juce::Image soft(juce::Image::ARGB, 128, 96, false, juce::SoftwareImageType());
            std::cout << "   crear una juce::Image de software (128 x 96): "
                      << microseconds(std::chrono::steady_clock::now() - ts) << " us\n";
            const auto ti = std::chrono::steady_clock::now();
            juce::Image first(juce::Image::ARGB, 128, 96, false);
            std::cout << "   crear la primera juce::Image del proceso (128 x 96): "
                      << microseconds(std::chrono::steady_clock::now() - ti) << " us\n";
            for (int i = 0; i < 3; ++i)
            {
                (void)rig.engine->requestThumbnail(pl(22 + static_cast<std::uint32_t>(i)), 128);
                const auto payload = rig.engine->thumbnailPayload(pl(22 + static_cast<std::uint32_t>(i)));
                const auto td = std::chrono::steady_clock::now();
                const auto decoded = ThumbnailCache::decode(*payload);
                std::cout << "   decodificar una miniatura RGBA de " << payload->width << " x " << payload->height
                          << ": " << microseconds(std::chrono::steady_clock::now() - td)
                          << " us (valida: " << decoded.isValid() << ")\n";
            }
            t0 = std::chrono::steady_clock::now();
            // Sólo la petición al motor simulado (que avisa a la vista del Rack), sin tocar el botón.
            (void)rig.engine->requestThumbnail(pl(20), 128);
            std::cout << "   una petición suelta al mock con el Rack a la vista: "
                      << microseconds(std::chrono::steady_clock::now() - t0) << " us\n";
            t0 = std::chrono::steady_clock::now();
            (void)rig.engine->requestThumbnail(pl(21), 128);
            std::cout << "   la segunda: " << microseconds(std::chrono::steady_clock::now() - t0) << " us\n";
            t0 = std::chrono::steady_clock::now();
        }
        rig.chain->thumbnailsButton().onClick();
        const double first = microseconds(std::chrono::steady_clock::now() - t0);
        t0 = std::chrono::steady_clock::now();
        rig.chain->thumbnailsButton().onClick();
        rig.chain->thumbnailsButton().onClick();
        const double again = microseconds(std::chrono::steady_clock::now() - t0) / 2;
        std::cout << (published ? "con" : "sin") << " miniaturas publicadas: primer toque " << first
                  << " us, toques siguientes " << again << " us (peticiones " << rig.engine->thumbnailRequestCount()
                  << ")\n";
    }
    return 0;
}
