// WS-033: capturas de la biblioteca de plugins SIN ventana: monta RackView fuera del escritorio y guarda PNG con
// createComponentSnapshot. No roba el primer plano, no manda entrada al sistema y no abre ningun dispositivo de audio.
// No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-plugins-capture <directorio-de-salida>

#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
/// Biblioteca sin plugins: para la captura del estado vacio.
class EmptyLibrary final : public IPluginLibrarySource
{
public:
    const std::vector<PluginDescription>& catalog() const override
    {
        return catalog_;
    }
    const ScannerState& scanner() const override
    {
        return scanner_;
    }
    std::vector<BlacklistEntry> blacklist() const override
    {
        return {};
    }
    CommandResult startScan(bool) override
    {
        return CommandResult::Ok;
    }
    CommandResult cancelScan() override
    {
        return CommandResult::NoChange;
    }
    CommandResult unblacklist(const std::string&) override
    {
        return CommandResult::NotFound;
    }
    CommandResult addPlugin(ChannelId, const PluginRef&, int) override
    {
        return CommandResult::Unsupported;
    }
    void setLibraryListener(std::function<void()>) override
    {
    }

private:
    std::vector<PluginDescription> catalog_;
    ScannerState scanner_;
};

void save(juce::Component& c, const juce::File& file)
{
    const auto image = c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "guardado " << file.getFullPathName() << "\n";
}

struct Variant
{
    Density density;
    ThemeMode theme;
    juce::String name() const
    {
        return juce::String(densityName(density)) + "-" + (theme == ThemeMode::Dark ? "dark" : "light");
    }
};

const Variant kAll[] = {{Density::Normal, ThemeMode::Dark},
                        {Density::Touch, ThemeMode::Dark},
                        {Density::Normal, ThemeMode::Light},
                        {Density::Touch, ThemeMode::Light}};

struct Rig
{
    Rig(Density d, ThemeMode t, IPluginLibrarySource* library = nullptr, MockScenario scenario = MockScenario::Demo,
        EditionLimits limits = EditionLimits::unlimited())
    {
        std::string error;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, scenario, limits, engine, error))
        {
            std::cerr << "No se pudo cargar el fixture: " << error << "\n";
            std::exit(2);
        }
        RackViewOptions options;
        options.density = d;
        options.theme = t;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(library != nullptr ? library : static_cast<IPluginLibrarySource*>(engine.get()));
        rack->setSize(1280, d == Density::Touch ? 900 : 800);
    }
    void act(const juce::String& action)
    {
        const auto result = rack->runAction(action);
        if (result != "ok")
            std::cout << "  accion '" << action << "' -> " << result << "\n";
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-plugins-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const auto file = [&](const juce::String& name) { return out.getChildFile(name + ".png"); };

    // 1. Lista (modo explorar, sin seleccion) en las cuatro combinaciones.
    for (const auto& v : kAll)
    {
        Rig r(v.density, v.theme);
        r.act("view:plugins");
        save(*r.rack, file("05-plugins-lista-" + v.name()));
    }

    // 2. Busqueda sin acentos ("brujula" encuentra "Brújula DSP").
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        r.act("plugins:search:brujula");
        save(*r.rack, file(juce::String("05-plugins-busqueda-") + densityName(d) + "-dark"));
    }

    // 3. Filtros combinados: VST3 + Dinamica.
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        r.act("plugins:format:VST3");
        r.act(juce::String::fromUTF8("plugins:category:Dinámica"));
        save(*r.rack, file(juce::String("05-plugins-filtros-") + densityName(d) + "-dark"));
    }

    // 4. Detalle de un plugin seleccionado (con sidechain), en las cuatro combinaciones.
    for (const auto& v : kAll)
    {
        Rig r(v.density, v.theme);
        r.act("plugins:search:compresor");
        r.act("plugins:select:1");
        save(*r.rack, file("05-plugins-detalle-" + v.name()));
    }

    // 5. Favoritos: dos estrellas y el filtro activo.
    {
        Rig r(Density::Normal, ThemeMode::Dark);
        r.act("plugins:star:3");
        r.act("plugins:star:9");
        r.act("plugins:select:9");
        save(*r.rack, file("05-plugins-favoritos-normal-dark"));
        r.act("plugins:fav");
        save(*r.rack, file("05-plugins-favoritos-filtro-normal-dark"));
    }

    // 6. Escaneando con progreso (a mitad de un escaneo completo) y el resumen al terminar.
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        r.act("plugins:scanall");
        r.act("plugins:tick:2.9");
        save(*r.rack, file(juce::String("05-plugins-escaneando-") + densityName(d) + "-dark"));
        r.act("plugins:tick:10");
        save(*r.rack, file(juce::String("05-plugins-escaneo-fin-") + densityName(d) + "-dark"));
    }
    {
        Rig r(Density::Normal, ThemeMode::Light);
        r.act("plugins:scanall");
        r.act("plugins:tick:4.2");
        save(*r.rack, file("05-plugins-escaneando-normal-light"));
    }

    // 7. Archivos que fallaron (lista negra) en las cuatro combinaciones; y tras Reintentar.
    for (const auto& v : kAll)
    {
        Rig r(v.density, v.theme);
        r.act("plugins:tab:failed");
        save(*r.rack, file("05-plugins-fallaron-" + v.name()));
    }
    {
        Rig r(Density::Normal, ThemeMode::Dark);
        r.act("plugins:tab:failed");
        r.act("plugins:retry:1");
        r.act("plugins:tick:3");
        save(*r.rack, file("05-plugins-fallaron-reintento-normal-dark"));
    }

    // 8. Estados vacios: sin plugins (hay que escanear) y filtro sin resultados.
    for (const auto d : {Density::Normal, Density::Touch})
    {
        EmptyLibrary empty;
        Rig r(d, ThemeMode::Dark, &empty);
        r.act("view:plugins");
        save(*r.rack, file(juce::String("05-plugins-vacio-") + densityName(d) + "-dark"));
    }
    {
        EmptyLibrary empty;
        Rig r(Density::Normal, ThemeMode::Light, &empty);
        r.act("view:plugins");
        save(*r.rack, file("05-plugins-vacio-normal-light"));
    }
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        r.act("plugins:search:zzzz");
        save(*r.rack, file(juce::String("05-plugins-sin-resultados-") + densityName(d) + "-dark"));
    }

    // 9. Flujo "(+)": Rack antes, biblioteca en modo elegir y Rack despues con el plugin en el slot.
    for (const auto d : {Density::Normal, Density::Touch})
    {
        const juce::String tag = juce::String(densityName(d)) + "-dark";
        Rig r(d, ThemeMode::Dark);
        save(*r.rack, file("05-plugins-flujo-1-rack-antes-" + tag));
        r.act("plus:ch2"); // el "(+)" de la cadena de Bajo
        save(*r.rack, file("05-plugins-flujo-2-elegir-" + tag));
        r.act("plugins:search:ecualizador");
        r.act("plugins:select:1");
        save(*r.rack, file("05-plugins-flujo-3-seleccion-" + tag));
        r.act("plugins:pick");
        save(*r.rack, file("05-plugins-flujo-4-rack-despues-" + tag));
    }
    {
        Rig r(Density::Touch, ThemeMode::Light);
        r.act("plus:ch2");
        r.act("plugins:select:4");
        save(*r.rack, file("05-plugins-flujo-2-elegir-touch-light"));
    }

    // 10. Limite de referencia (5 plugins): el fixture trae 2; los tres siguientes entran y el sexto no.
    {
        Rig r(Density::Normal, ThemeMode::Dark, nullptr, MockScenario::FixtureOnly, kReferenceLimits);
        for (int i = 0; i < 3; ++i)
        {
            r.act("plus:ch4");
            r.act("plugins:select:" + juce::String(i + 2));
            r.act("plugins:pick"); // 3/5, 4/5, 5/5
        }
        r.act("plus:ch4");
        r.act("plugins:select:6");
        save(*r.rack, file("05-plugins-limite-free-antes-normal-dark"));
        r.act("plugins:pick"); // LimitReached: se queda abierta con el aviso
        save(*r.rack, file("05-plugins-limite-free-normal-dark"));
    }

    // 11. SHOW activo: cargar bloqueado y escaneo avisado.
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Rig r(d, ThemeMode::Dark);
        r.act("plus:ch1");
        r.act("plugins:select:2");
        r.act("show:1");
        r.act("plugins:pick"); // Locked
        save(*r.rack, file(juce::String("05-plugins-show-") + densityName(d) + "-dark"));
    }

    // 12. Modo explorar con el canal destino cambiado con las flechas.
    {
        Rig r(Density::Normal, ThemeMode::Dark);
        r.act("view:plugins");
        r.act("plugins:select:6");
        r.act("plugins:channel:2");
        save(*r.rack, file("05-plugins-explorar-canal-normal-dark"));
    }
    return 0;
}
