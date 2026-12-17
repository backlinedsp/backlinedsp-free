// WS-219 (c): capturas SIN ventana de los retoques de la revisión v3: el borde de arrastre en reposo, con el ratón
// encima y arrastrando (Normal y Táctil, 1366 px), el botón «Escuchar entrada» con los auriculares en reposo y pulsado,
// y la tira del Rack con la franja «ESCUCHANDO ENTRADA» (ancha, estrecha y sin ella). La vista se pinta en una imagen:
// no se crea ninguna ventana de escritorio, no se abre ningún dispositivo y no se simula ninguna entrada (los eventos
// se mandan por la API del componente, en el orden real de JUCE). Uso: backlinedsp-ws219c-capture
// <directorio-de-salida>. No es un test: se lanza a mano.

#include "CaptureLanguage.h"
#include "CaptureSamples.h" // WS-328
#include "CaptureSession.h" // WS-333
#include "CaptureSource.h"  // WS-333
#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChannelColumn.h"
#include "backlinedsp/ui/PanelSideColumns.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/PanelSideLogic.h"

#include <iostream>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

namespace
{
void saveImage(const juce::Image& image, const juce::File& file)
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

SessionModel session()
{
    SessionModel s;
    s.name = backlinedsp::ui::capture_lang::sample("Directo", "Live"); // WS-328
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 1);
    voz.chain = {PluginId{1}, PluginId{2}};
    auto bajo = makeChannel(2, "Bajo", 2, 2);
    bajo.chain = {PluginId{3}};
    s.channels = {voz, bajo};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp voz"), makePlugin(3, "Comp bajo")};
    s.nextId.ch = 3;
    s.nextId.pl = 4;
    return s;
}

struct Rig
{
    Rig(Density d, int width, int height)
    {
        engine = backlinedsp::ui::capture_lang::makeMockEngine(session(), EditionLimits::unlimited());
        engine->setStageGainsPublished(true);
        engine->setInputListenPublished(true);
        for (std::uint32_t n = 1; n <= 3; ++n)
        {
            engine->setHasEditor(pl(n), true);
            engine->setEditorNaturalSize(pl(n), 600, 536);
        }
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark; // Clásico oscuro
        source = std::make_unique<backlinedsp::ui::capture_lang::CaptureSourceHolder>(*engine);
        rack = std::make_unique<RackView>(source->get(), options);
        rack->setPluginLibrary(engine.get());
        rack->onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false); // nunca pide el primer plano
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(false);
        };
        rack->floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
        rack->floatingEditors().setDisplayOverride(0);
        rack->setSize(width, height);
        rack->setVisible(true); // sin ventana: sólo la marca
    }
    ~Rig()
    {
        rack->floatingEditors().closeAll();
    }
    PluginScreen& open(std::uint32_t plugin)
    {
        rack->showPluginScreen(true, pl(plugin));
        return *rack->pluginScreen();
    }
    void feedMeters(PluginScreen& s)
    {
        for (const double t : {1.1, 1.4, 1.7})
        {
            engine->update(t);
            s.updateMeters();
        }
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<backlinedsp::ui::capture_lang::CaptureSourceHolder>
        source; // WS-333: en inglés, parámetros y MIDI de ejemplo en inglés
    std::unique_ptr<RackView> rack;
};

int failures = 0;
void expect(bool ok, const std::string& what)
{
    std::cout << (ok ? "  [ok] " : "  [FALLO] ") << what << "\n";
    if (!ok)
        ++failures;
}

juce::MouseEvent mouseAt(juce::Component& c, juce::Point<int> p, bool dragged = false)
{
    const auto pf = p.toFloat();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pf, juce::ModifierKeys(), 0.0f, 0.0f,
                            0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), pf, juce::Time::getCurrentTime(), 1,
                            dragged);
}

/// Toda la vista y, ampliado `zoom` veces, el recorte `area` (en coordenadas del Rack).
void saveWithZoom(Rig& rig, const juce::File& dir, const juce::String& name, juce::Rectangle<int> area, float zoom)
{
    saveImage(rig.rack->createComponentSnapshot(rig.rack->getLocalBounds(), true, 1.0f),
              dir.getChildFile(name + ".png"));
    saveImage(rig.rack->createComponentSnapshot(area.constrainedWithin(rig.rack->getLocalBounds()), true, zoom),
              dir.getChildFile(name + "-zoom.png"));
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-326: BACKLINEDSP_TEST_LANG; sin ella, español
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws219c-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const bool touch = density == Density::Touch;
        const int h = touch ? 900 : 768;
        const juce::String tag = juce::String(touch ? "tactil" : "normal") + "-1366";
        std::cout << "== " << tag << "\n";

        // ---- 1B / 4B: el borde de la columna del canal (derecha) en sus tres estados, y el de la franja ----
        for (const char* which : {"columna", "franja"})
            for (const char* state : {"reposo", "encima", "arrastre"})
            {
                Rig r(density, 1366, h);
                auto& s = r.open(1);
                r.feedMeters(s);
                auto& e = std::string(which) == "franja" ? s.stripEdge() : s.channelEdge();
                if (std::string(state) == "encima")
                    e.mouseEnter(mouseAt(e, {e.borderX(), 40}));
                if (std::string(state) == "arrastre")
                {
                    e.mouseDown(mouseAt(e, {e.borderX(), 40}));
                    e.mouseDrag(mouseAt(e, {e.borderX() + (std::string(which) == "franja" ? 12 : -12), 40}, true));
                }
                std::cout << which << " / " << state << ": zona de agarre " << e.getWidth() << " x " << e.getHeight()
                          << " px, hueco del editor " << s.bodyBounds().getWidth() << " px, columnas de "
                          << s.inputStripBounds().getWidth() << " px\n";
                expect(e.lit() == (std::string(state) != "reposo"), "acento sólo con ratón encima o arrastrando");
                const auto inScreen = s.getLocalArea(&e, e.getLocalBounds());
                const auto areaInRack = r.rack->getLocalArea(
                    &s, inScreen.expanded(40, 0).withY(inScreen.getCentreY() - 70).withHeight(140));
                saveWithZoom(r, out, "01-borde-" + juce::String(which) + "-" + juce::String(state) + "-" + tag,
                             areaInRack, 4.0f);
                if (std::string(state) == "arrastre")
                {
                    e.mouseUp(mouseAt(e, {e.borderX(), 40}, true));
                    e.cancelDrag();
                }
            }

        // ---- 5B y «otro cliente»: el botón con auriculares en reposo, pulsado por mí y mantenido por otro ----
        for (const char* state : {"reposo", "pulsado", "otro-cliente"})
        {
            Rig r(density, 1366, h);
            r.engine->setInputGainDb(ch(1), 6.0f);
            auto& s = r.open(1);
            const bool pressed = std::string(state) == "pulsado";
            const bool other = std::string(state) == "otro-cliente";
            if (pressed)
                s.inputStrip().listenButton().press();
            if (other)
                r.engine->setOtherClientListening(ch(1), true);
            s.refresh();
            r.feedMeters(s);
            auto& b = s.inputStrip().listenButton();
            std::cout << "boton / " << state << ": " << b.getWidth() << " x " << b.getHeight() << " px, icono "
                      << (b.icon() == Icon::Headphones ? "auriculares" : "OTRO") << ", relleno "
                      << (b.active() ? "si" : "no") << ", contorno " << (b.outlined() ? "si" : "no") << "\n";
            expect(b.icon() == s.listenButton().icon(), "el mismo icono que «Escuchar sin plugin»");
            expect(b.active() == pressed && b.outlined() == other,
                   "relleno sólo pulsado por mí; contorno sólo de otro");
            const auto bb = r.rack->getLocalArea(&s.inputStrip(), b.getBounds().expanded(30, 60));
            saveWithZoom(r, out, "02-boton-" + juce::String(state) + "-" + tag, bb, 3.0f);
            if (pressed)
                b.release();
        }

        // ---- 6A: la tira del Rack con y sin el aviso (ancha) y con el ancho mínimo ----
        for (const bool minimum : {false, true})
            for (const bool listening : {false, true})
            {
                MockEngine engine(backlinedsp::ui::capture_lang::localizedSession(session()),
                                  EditionLimits::unlimited());
                engine.setInputListenPublished(true);
                if (listening)
                    engine.setOtherClientListening(ch(1), true);
                ChannelColumn col(engine);
                col.setStyle(ThemeMode::Dark, density, TextScale::Normal);
                col.setView(engine.state().channels[0], 0, false, {});
                const int width = minimum ? ChannelColumn::minWidth(density) : 420;
                col.setSize(width, h - 120);
                std::cout << "tira " << width << " px / " << (listening ? "escuchando" : "sin escucha") << ": texto «"
                          << col.listenCaptionText().toStdString() << "», titulo accesible «"
                          << col.getTitle().toStdString() << "»\n";
                if (listening && !minimum)
                    expect(col.listenCaptionText() == ui::tr("app.rack.strip.listening"),
                           "el texto entero cabe (tira ancha)");
                saveImage(col.createComponentSnapshot(col.getLocalBounds().withHeight(col.getHeight() / 2), true, 2.0f),
                          out.getChildFile(juce::String("03-tira-") + (minimum ? "minima-" : "ancha-") +
                                           (listening ? "escuchando-" : "sin-escucha-") + tag + ".png"));
            }
        // el texto que cabe según el ancho (la tira más estrecha ya cabe entera)
        {
            MockEngine engine(backlinedsp::ui::capture_lang::localizedSession(session()), EditionLimits::unlimited());
            engine.setInputListenPublished(true);
            engine.setOtherClientListening(ch(1), true);
            juce::String lastText = "-";
            for (int width = 60; width <= 320; ++width)
            {
                ChannelColumn col(engine);
                col.setStyle(ThemeMode::Dark, density, TextScale::Normal);
                col.setView(engine.state().channels[0], 0, false, {});
                col.setSize(width, h - 120);
                const auto text = col.listenCaptionText();
                if (text != lastText)
                {
                    std::cout << "  desde " << width << " px de tira: «" << text.toStdString() << "» (titulo "
                              << col.titleBounds().getWidth() << " px)\n";
                    lastText = text;
                }
            }
        }
    }
    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    if (failures != 0)
        std::cout << "FALLOS: " << failures << "\n";
    return (desktopAfter == desktopBefore && failures == 0) ? 0 : 4;
}
