// WS-114 (d): capturas del modo Mapping SIN ventana: monta RackView fuera del escritorio sobre MockEngine y guarda PNG
// con createComponentSnapshot. No roba el primer plano, no abre dispositivos ni simula entrada del sistema (las
// pulsaciones de la captura de tecla se construyen en código). No forma parte de ctest; se lanza a mano.
//
// Uso: backlinedsp-ws114d-capture <directorio-de-salida>
// Genera d-05-<estado>-<densidad>-<tema>.png (Normal 1366x768 y Táctil 1280x800, oscuro; la tabla también en claro y a
// 1024 px de ancho): tabla con todas las fuentes, filtro, aprendiendo, captura de tecla, conflicto de tecla, SHOW y
// vacío.

#include "Ws144PatchMenu.h"
#include "backlinedsp/ui/MappingPanels.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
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

const char* densityTag(Density d)
{
    return d == Density::Touch ? "tactil" : "normal";
}
const char* themeTag(ThemeMode t)
{
    return t == ThemeMode::Dark ? "oscuro" : "claro";
}

ControlAction muteOf(ChannelId c)
{
    ControlAction a;
    a.kind = ControlActionKind::SetMute;
    a.channel = c;
    return a;
}

/// Una sesión con de todo: parámetro con rango, bypass, mute, paso de snapshot, pánico, una tecla y OSC encendido.
void populate(MockEngine& e)
{
    e.setMidiDevice(e.midiDevices()[1].id);
    const auto& st = e.state();
    // La demo trae un Program Change en cada snapshot: se quita el del segundo para enseñar un hueco «Sin asignar».
    e.setSnapshotTrigger(st.snapshots[1].id, std::nullopt);
    const auto plugin = st.channels[0].slots[0].id;
    const auto detail = e.pluginDetail(plugin);
    ControlAction param;
    param.kind = ControlActionKind::SetParam;
    param.param = {plugin, detail.params[0].id};
    param.min = 0.1f;
    param.max = 0.9f;
    e.addBinding({MidiSourceKind::ControlChange, 1, 7, std::nullopt}, param, "Gain");
    ControlAction bypass;
    bypass.kind = ControlActionKind::SetBypass;
    bypass.plugin = st.channels[1].slots[0].id;
    e.addBinding({MidiSourceKind::ControlChange, 1, 20, std::nullopt}, bypass, "Bypass");
    e.addBinding({MidiSourceKind::Note, 10, 40, std::nullopt}, muteOf(st.channels[2].id), "Mute");
    ControlAction next;
    next.kind = ControlActionKind::StepSnapshot;
    next.step = 1;
    e.addBinding({MidiSourceKind::Note, 10, 41, std::nullopt}, next, "Siguiente");
    e.learnPanic();
    e.update(1.0);
    e.update(2.0);
    e.setSnapshotKeyTrigger(e.state().snapshots[0].id, "F5");
    e.simulateMidi({MidiSourceKind::ControlChange, 1, 7, 87, 0});
}

struct Shot
{
    Shot(Density d, ThemeMode t, int w, int h, bool populated = true) : density(d), theme(t)
    {
        std::string error;
        auto limits = kReferenceLimits;
        limits.pluginInstances = EditionLimits::kUnlimited;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, limits, engine, error))
        {
            std::cerr << "No se pudo cargar el fixture: " << error << "\n";
            std::exit(2);
        }
        view = std::make_unique<RackView>(*engine, RackViewOptions{d, t, false});
        view->setPluginLibrary(engine.get(), {});
        view->setSize(w, h);
        if (populated)
            populate(*engine);
        view->showMode(Mode::Mapping);
    }
    MappingView& mapping()
    {
        return *view->mappingView();
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> view;
    Density density;
    ThemeMode theme;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws114d-capture <directorio>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    const auto shoot = [&](Shot& s, const char* state, const char* suffix = "")
    {
        save(*s.view, out.getChildFile(juce::String("d-05-") + state + "-" + densityTag(s.density) + "-" +
                                       themeTag(s.theme) + suffix + ".png"));
    };

    for (const auto d : {Density::Normal, Density::Touch})
    {
        const int w = d == Density::Touch ? 1280 : 1366;
        const int h = d == Density::Touch ? 800 : 768;

        for (const auto theme : {ThemeMode::Dark, ThemeMode::Light})
        {
            Shot s(d, theme, w, h);
            shoot(s, "tabla");
        }

        {
            Shot s(d, ThemeMode::Dark, w, h);
            s.mapping().sourceChip(MapSource::ControlChange).onClick();
            shoot(s, "filtro-cc");
            s.mapping().allSourcesChip().onClick();
            s.mapping().setFilterText(juce::String::fromUTF8("estrofa"));
            shoot(s, "filtro-texto");
            s.mapping().setFilterText("zzzz");
            shoot(s, "vacio");
        }
        {
            Shot s(d, ThemeMode::Dark, w, h);
            (void)ws144::pickFromMenu(s.mapping().channelSelect(), "1 ");
            shoot(s, "filtro-canal");
        }
        {
            // Aprender el Program Change del segundo snapshot (que no tiene): antes, esperando y asignado.
            Shot s(d, ThemeMode::Dark, w, h);
            const auto id = "sn" + std::to_string(s.engine->state().snapshots[1].id.value) + ":pc";
            shoot(s, "aprender-0-antes");
            s.view->runAction("mapping:learn:" + id);
            shoot(s, "aprender-1-esperando");
            s.view->runAction("mapping:tick:3");
            shoot(s, "aprender-2-asignado");
        }
        {
            // Captura de la tecla del segundo snapshot, rechazo de una reservada y conflicto con la del primero.
            Shot s(d, ThemeMode::Dark, w, h);
            const auto id = "sn" + std::to_string(s.engine->state().snapshots[1].id.value) + ":key";
            if (d == Density::Normal)
            {
                s.view->runAction("mapping:key:" + id);
                shoot(s, "tecla-0-capturando");
                s.view->runAction("mapping:chord:ctrl+Space");
                shoot(s, "tecla-1-reservada");
                s.view->runAction("mapping:chord:F5");
                shoot(s, "tecla-2-conflicto");
                s.view->runAction("mapping:reassign");
                shoot(s, "tecla-3-reasignada");
            }
            else
            {
                // Táctil no captura teclas: el botón está atenuado y la fila lo dice en su título.
                shoot(s, "tecla-sin-teclado");
            }
        }
        {
            Shot s(d, ThemeMode::Dark, w, h);
            s.engine->setShowMode(true);
            shoot(s, "show");
        }
    }

    // Sesión sin asignaciones: sólo los huecos (la demo trae un Program Change en cada snapshot; se quitan)
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Shot s(d, ThemeMode::Dark, d == Density::Touch ? 1280 : 1366, d == Density::Touch ? 800 : 768, false);
        for (const auto& snapshot : std::vector<SnapshotView>(s.engine->state().snapshots))
            s.engine->setSnapshotTrigger(snapshot.id, std::nullopt);
        shoot(s, "sesion-sin-asignaciones");
    }

    // Etapa d2: el flujo «Añadir asignación» paso a paso, el aprendizaje desde el panel y el editor del rango.
    for (const auto d : {Density::Normal, Density::Touch})
    {
        const int w = d == Density::Touch ? 1280 : 1366;
        const int h = d == Density::Touch ? 800 : 768;
        {
            Shot s(d, ThemeMode::Dark, w, h);
            s.mapping().openAdd();
            shoot(s, "anadir-0-accion");
            auto& p = *s.mapping().addPanel();
            p.chooseAction(MapAction::Param);
            shoot(s, "anadir-1-canal");
            const auto channel = s.engine->state().channels[0];
            p.chooseChannel(channel.id);
            shoot(s, "anadir-2-plugin");
            p.choosePlugin(channel.slots[0].id);
            shoot(s, "anadir-3-parametro");
            p.setSearch(juce::String::fromUTF8("a"));
            shoot(s, "anadir-3b-parametro-busqueda");
            p.setSearch({});
            p.chooseParam(s.engine->pluginDetail(channel.slots[0].id).params[0].id);
            p.setKind(MidiSourceKind::ControlChange);
            p.setNumber(11);
            p.setRange(0.2f, 0.8f, true);
            shoot(s, "anadir-4-origen");
            p.setNumber(300);
            shoot(s, "anadir-4b-origen-error");
            p.setNumber(11);
            p.learnButton().onClick();
            shoot(s, "anadir-5-aprendiendo");
            s.view->runAction("mapping:tick:3");
            shoot(s, "anadir-6-asignado");
        }
        {
            Shot s(d, ThemeMode::Dark, w, h);
            s.view->runAction("mapping:source:cc");
            const auto id = bindingIdToString(s.engine->state().control.bindings[0].id);
            s.mapping().rowViewById(id)->rangeButton().onClick();
            shoot(s, "rango");
        }
        {
            Shot s(d, ThemeMode::Dark, w, h);
            s.engine->setShowMode(true);
            s.mapping().openAdd(); // con SHOW no se abre: la captura enseña el botón atenuado y la línea de SHOW
            shoot(s, "anadir-show");
        }
    }

    // La ventana más estrecha prevista (1024 px): Normal en columnas y Táctil en dos líneas.
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Shot s(d, ThemeMode::Dark, 1024, d == Density::Touch ? 768 : 640);
        shoot(s, "tabla", "-1024");
    }
    return 0;
}
