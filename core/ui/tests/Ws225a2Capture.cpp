// WS-225 (a2): capturas SIN ventana de la cabecera de la tira con el nombre como botón (flecha «›», sin el botón de
// acceso rápido): Normal y Táctil a 1366 con bancos (seis y cinco por banco), la tira ancha a 1920, un nombre largo de
// 20 letras y la tira con «ESCUCHANDO ENTRADA» (estrecha y ancha). Cada escena sale entera y recortada a la cabecera (a
// doble tamaño). Imprime las medidas reales (tira, nombre, texto de la escucha). Con la fuente simulada (MockEngine),
// Clásico oscuro; no se crea ninguna ventana de escritorio, no se abre ningún dispositivo y no se simula ninguna
// entrada. Uso: backlinedsp-ws225a2-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "CaptureLanguage.h"
#include "CaptureSamples.h" // WS-328
#include "CaptureSession.h" // WS-333
#include "ChainTestSupport.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/rack/MockEngine.h"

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

SessionModel session(int inputs, const char* longName)
{
    static const char* names[] = {"Voz",    "Coro",          "Bombo", "Caja",  "Toms", "Bajo", "Guitarra L",
                                  "Teclas", "A\xC3\xA9reos", "Sax",   "Tromp", "Perc", "Pad"};
    SessionModel s;
    s.id = "a2";
    s.name = backlinedsp::ui::capture_lang::sample("Directo", "Live"); // WS-328
    s.audio.sampleRate = 48000.0;
    std::uint32_t pluginId = 1;
    const auto groupId = static_cast<std::uint32_t>(inputs + 1);
    for (int i = 1; i <= inputs; ++i)
    {
        std::string name = i <= 13 ? names[i - 1] : "Canal " + std::to_string(i);
        if (i == 2 && longName != nullptr)
            name = longName;
        auto c = makeChannel(static_cast<std::uint32_t>(i), name.c_str(), i, 1);
        for (int p = 0; p < (i % 3 == 0 ? 0 : (i % 2 == 0 ? 1 : 2)); ++p)
        {
            s.plugins.push_back(makePlugin(pluginId, p == 0 ? "EQ" : "Comp"));
            c.chain.push_back(PluginId{pluginId++});
        }
        if (inputs > 6 && (i == 3 || i == 4 || i == 5 || i == 9))
            c.outBus = ChannelId{groupId};
        s.channels.push_back(c);
    }
    if (inputs > 6)
    {
        auto g = makeChannel(groupId,
                             "Bater\xC3\xAD"
                             "a",
                             0, 1);
        g.kind = ChannelKind::Bus;
        g.busRole = BusRole::Group;
        s.channels.push_back(g);
        auto fx = makeChannel(groupId + 1, "Reverb", 0, 1);
        fx.kind = ChannelKind::Bus;
        s.channels.push_back(fx);
    }
    s.nextId.ch = static_cast<std::uint32_t>(s.channels.size()) + 2;
    s.nextId.pl = pluginId;
    return s;
}

struct Rig
{
    Rig(Density d, int width, int height, int inputs, const char* longName = nullptr, bool listen = false)
    {
        engine = backlinedsp::ui::capture_lang::makeMockEngine(session(inputs, longName), EditionLimits::unlimited());
        if (listen)
        {
            engine->setInputListenPublished(true);
            engine->setInputListen(ChannelId{2}, true);
        }
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(width, height);
        rack->setVisible(true);
        for (const double t : {1.1, 1.4, 1.9})
        {
            engine->update(t);
            for (int i = 0; i < rack->columnCount(); ++i)
                rack->column(i)->setMeters(engine->meters(rack->column(i)->channelId()));
            rack->updatePeakHolds();
        }
    }
    /// Entera y recortada a la cabecera de las tres primeras tiras visibles (a doble tamaño).
    void save(const juce::File& dir, const juce::String& name)
    {
        const auto image = rack->createComponentSnapshot(rack->getLocalBounds(), true, 1.0f);
        saveImage(image, dir.getChildFile(name + ".png"));
        juce::Rectangle<int> crop;
        int n = 0;
        for (int i = 0; i < rack->columnCount() && n < 3; ++i)
        {
            auto* c = rack->column(i);
            if (!c->isVisible())
                continue;
            crop = crop.getUnion(
                rack->getLocalArea(c, juce::Rectangle<int>(0, 0, c->getWidth(), c->titleBounds().getBottom() + 4)));
            ++n;
        }
        if (!crop.isEmpty())
        {
            auto head = image.getClippedImage(crop.expanded(2, 2).getIntersection(image.getBounds()));
            saveImage(head.rescaled(head.getWidth() * 2, head.getHeight() * 2, juce::Graphics::highResamplingQuality),
                      dir.getChildFile(name + "-cabecera.png"));
        }
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

void report(Rig& r, const std::string& tag)
{
    std::cout << "[medidas] " << tag << ": " << r.rack->bankSize() << " por banco";
    for (int i = 0; i < r.rack->columnCount(); ++i)
        if (r.rack->column(i)->isVisible())
        {
            auto* c = r.rack->column(i);
            std::cout << ", tira " << c->getWidth() << " px, nombre " << c->titleBounds().getWidth() << " px, flecha "
                      << c->nameArrowWidth() << " px, texto de escucha \"" << c->listenCaptionText().toStdString()
                      << "\"";
            break;
        }
    if (r.rack->columnCount() > 1 && r.rack->column(1)->isVisible() && r.rack->column(1)->view().listenInput)
        std::cout << ", canal 2 (escucha): texto \"" << r.rack->column(1)->listenCaptionText().toStdString()
                  << "\" en una tira de " << r.rack->column(1)->getWidth() << " px";
    std::cout << "\n";
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage(); // WS-326: BACKLINEDSP_TEST_LANG; sin ella, español
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws225a2-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();
    int failures = 0;
    const auto expect = [&](bool ok, const std::string& what)
    {
        std::cout << (ok ? "  [ok] " : "  [FALLO] ") << what << "\n";
        if (!ok)
            ++failures;
    };

    {
        Rig r(Density::Normal, 1366, 768, 13);
        expect(r.rack->bankMode() && r.rack->bankSize() == 6, "Normal 1366: seis por banco");
        report(r, "Normal 1366 con bancos");
        r.save(out, "01-cabecera-normal-1366");
    }
    {
        Rig r(Density::Touch, 1366, 900, 13);
        expect(r.rack->bankMode() && r.rack->bankSize() == 5, "Tactil 1366: cinco por banco");
        report(r, "Tactil 1366 con bancos");
        r.save(out, "02-cabecera-tactil-1366");
    }
    {
        Rig r(Density::Normal, 1920, 1080, 4);
        expect(!r.rack->bankBarShown(), "Normal 1920 con 4 canales: sin barra");
        report(r, "Normal 1920 tira ancha (sin barra)");
        r.save(out, "03-tira-ancha-normal-1920-sin-barra");
    }
    {
        Rig r(Density::Normal, 1920, 1080, 13);
        expect(r.rack->bankMode() && r.rack->bankSize() == 6, "Normal 1920: seis por banco");
        report(r, "Normal 1920 con bancos");
        r.save(out, "04-cabecera-normal-1920");
    }
    {
        Rig r(Density::Touch, 1920, 1080, 13);
        expect(r.rack->bankMode() && r.rack->bankSize() == 6, "Tactil 1920: seis por banco");
        report(r, "Tactil 1920 con bancos");
        r.save(out, "05-cabecera-tactil-1920");
    }
    for (const auto d : {Density::Normal, Density::Touch})
    {
        const bool touch = d == Density::Touch;
        Rig r(d, 1366, touch ? 900 : 768, 13, "Guitarra acust. izq."); // 20 letras
        report(r, std::string("nombre largo ") + (touch ? "Tactil" : "Normal") + " 1366");
        r.save(out, std::string("06-nombre-largo-") + (touch ? "tactil" : "normal") + "-1366");
    }
    {
        // Cuatro canales a 1366: sin barra, tira de 292 px: el aviso cabe entero bajo el nombre con la flecha
        Rig r(Density::Normal, 1366, 768, 4, nullptr, true);
        expect(!r.rack->bankBarShown(), "cuatro canales a 1366: sin barra");
        expect(r.rack->column(1)->view().listenInput, "el canal 2 escucha su entrada");
        expect(r.rack->column(1)->listenCaptionText() == ui::tr("app.rack.strip.listening"),
               "tira ancha (1366, sin barra): texto entero");
        report(r, "ESCUCHANDO ENTRADA Normal 1366 sin barra (tira ancha)");
        r.save(out, "07-escuchando-normal-1366-tira-ancha");
    }
    {
        // La tira de 175 px de un banco a 1366: no cabe ni «ESCUCHANDO»; sólo se ve el borde de acento
        Rig r(Density::Normal, 1366, 768, 13, nullptr, true);
        expect(r.rack->column(1)->view().listenInput, "el canal 2 escucha su entrada");
        // WS-326/328: el texto depende del idioma. En español ni «ESCUCHANDO» cabe en 175 px (sólo el borde). En inglés
        // la forma corta «LISTENING» sí cabe (la elige el propio producto según el ancho): se exige que salga y que sea
        // esa, no vacío. En otros idiomas (p. ej. el pseudo-idioma) se admite cualquiera de las dos cosas.
        const auto caption = r.rack->column(1)->listenCaptionText();
        const auto language = backlinedsp::i18n::language();
        const auto shortForm = ui::tr("app.rack.strip.listening.short");
        const bool captionOk = language == "es"   ? caption.isEmpty()
                               : language == "en" ? caption == shortForm
                                                  : (caption.isEmpty() || caption == shortForm);
        expect(captionOk, "tira de 175 px: en es sin texto (sólo el borde); en en, la forma corta «" +
                              shortForm.toStdString() + "» cabe y es la que sale");
        report(r, "ESCUCHANDO ENTRADA Normal 1366 con bancos (tira de 175 px: solo el borde)");
        r.save(out, "07b-escuchando-normal-1366-tira-175-solo-borde");
    }
    {
        Rig r(Density::Normal, 1920, 1080, 4, nullptr, true);
        report(r, "ESCUCHANDO ENTRADA Normal 1920 (tira ancha)");
        expect(r.rack->column(1)->listenCaptionText() == ui::tr("app.rack.strip.listening"),
               "tira ancha: texto entero");
        r.save(out, "08-escuchando-normal-1920-ancha");
    }
    expect(juce::Desktop::getInstance().getNumComponents() == desktopBefore, "ninguna ventana de escritorio");
    std::cout << (failures == 0 ? "sin fallos\n" : "HAY FALLOS\n");
    return failures == 0 ? 0 : 1;
}
