// WS-153 (fase c): capturas SIN ventana de la interfaz de los cortes de audio: el contador de la barra en sus tres
// aspectos, el panel con cortes, vacío, de un motor antiguo y con el audio parado, el consejo según el dispositivo, el
// historial con el detalle de una fila, la ayuda y Canales › Dispositivo. Todo se pinta en imágenes desde componentes
// (sin crear ninguna ventana de escritorio, sin abrir dispositivos de audio y sin simular entrada).
// Uso: backlinedsp-ws153c-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "ExtTestSupport.h"
#include "backlinedsp/ui/CortesPanel.h"
#include "backlinedsp/ui/HelpLayer.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
constexpr std::int64_t kNow = 1'800'000'000'000;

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

juce::Component* findHelp(juce::Component& root, const juce::String& id)
{
    for (auto* child : root.getChildren())
    {
        if (!child->isVisible())
            continue;
        if (help::idOf(*child) == id)
            return child;
        if (auto* found = findHelp(*child, id))
            return found;
    }
    return nullptr;
}

CutEntry cutEntry(std::uint64_t seq, CutKind kind, std::int64_t agoMs, const char* time, double valueMs = 23.0)
{
    CutEntry e;
    e.seq = seq;
    e.type = CutEntryType::Cut;
    e.kind = kind;
    e.source = kind == CutKind::Driver ? "driver" : "callback";
    e.valueMs = kind == CutKind::Driver ? 0.0 : valueMs;
    e.periodMs = 2.667;
    e.msSinceStreamStart = 220'000.0;
    e.atMs = kNow - agoMs;
    e.wallTimeMs = kNow - agoMs;
    e.wallTime = std::string("2026-11-12T") + time + ".000+01:00";
    return e;
}

CutEntry markEntry(std::uint64_t seq, CutEntryType type, const char* time)
{
    CutEntry e;
    e.seq = seq;
    e.type = type;
    e.wallTime = std::string("2026-11-12T") + time + ".000+01:00";
    e.wallTimeMs = kNow - 1'000'000;
    e.device = "Focusrite USB ASIO";
    e.backend = "ASIO";
    e.sampleRate = 48000.0;
    e.bufferSize = 128;
    e.reason = type == CutEntryType::DeviceLost ? "se desconectó el cable" : "user";
    return e;
}

CutsSince since(SinceReason reason, const char* time)
{
    CutsSince s;
    s.wallTimeMs = kNow - 600'000;
    s.wallTime = std::string("2026-11-12T") + time + ".000+01:00";
    s.reason = reason;
    return s;
}

/// Siete cortes desde las 21:04: dos sobrecargas, cuatro llamadas tardías y uno del driver; uno de arranque aparte.
CutsSummary busySummary(std::int64_t lastAgoMs)
{
    CutsSummary s;
    s.known = true;
    s.overload = 2;
    s.late = 4;
    s.driver = 1;
    s.total = 7;
    s.startup = 1;
    s.interruptions = 1;
    s.since = since(SinceReason::User, "21:04:10");
    s.last = cutEntry(11, CutKind::Late, lastAgoMs, "21:07:42", 23.0);
    s.lastSeq = 11;
    return s;
}

std::vector<CutEntry> busyLog(std::int64_t lastAgoMs)
{
    return {markEntry(1, CutEntryType::DeviceOpened, "20:58:02"),
            cutEntry(2, CutKind::Startup, 3'000'000, "20:58:03", 60.0),
            cutEntry(3, CutKind::Overload, 2'500'000, "21:00:41", 31.0),
            cutEntry(4, CutKind::Interruption, 2'000'000, "21:02:10", 4200.0),
            markEntry(5, CutEntryType::DeviceLost, "21:03:30"),
            markEntry(6, CutEntryType::DeviceRestored, "21:03:33"),
            markEntry(7, CutEntryType::Reset, "21:04:10"),
            cutEntry(8, CutKind::Late, 400'000, "21:05:02", 23.0),
            cutEntry(9, CutKind::Overload, 300'000, "21:06:12", 44.0),
            cutEntry(10, CutKind::Driver, 200'000, "21:06:31"),
            cutEntry(11, CutKind::Late, lastAgoMs, "21:07:42", 23.0)};
}

struct Rig
{
    explicit Rig(Density d, int width, int height, ThemeMode theme = ThemeMode::Dark)
    {
        std::string error;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error))
        {
            std::cerr << "No se pudo cargar el fixture: " << error << "\n";
            std::exit(2);
        }
        RackViewOptions options;
        options.density = d;
        options.theme = theme;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(width, height);
        rack->setVisible(true);
        rack->topBar().setClock([] { return kNow; });
        rack->cutsPanel().setClock([] { return kNow; });
        engine->setCutsNow(kNow, "2026-11-12T21:30:00.000+01:00");
        // El dispositivo es un ASIO (el consejo cambia con el tipo de dispositivo).
        AudioDeviceInfo device;
        device.backend = "ASIO";
        device.name = "Focusrite USB ASIO";
        device.inputNames = {"In 1", "In 2"};
        device.outputNames = {"Out 1", "Out 2"};
        device.sampleRates = {44100.0, 48000.0};
        device.bufferSizes = {64, 128, 256, 512};
        device.defaultSampleRate = 48000.0;
        device.defaultBufferSize = 128;
        (void)engine->selectAudioDevice(device);
        rack->showMode(Mode::Rack);
    }
    void publish(const CutsSummary& s, std::vector<CutEntry> log)
    {
        engine->injectCutsLog(std::move(log));
        engine->injectCuts(s);
    }
    void openPanel()
    {
        rack->topBar().cutsCounter().onClick();
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

/// La barra superior sola, con el contador en el aspecto que toca.
void saveBar(Density d, const CutsSummary& s, const juce::File& file, int width = 1366)
{
    RackTopBar bar;
    bar.setStyle(Theme(ThemeMode::Dark), d);
    bar.setSize(width, RackTopBar::preferredHeight(d));
    bar.setClock([] { return kNow; });
    RackState st;
    st.io.engine = EngineState::Running;
    st.io.xruns = s.total;
    st.io.cuts = s;
    st.sampleRate = 48000.0;
    st.bufferSize = 128;
    st.showName = "Bar La Ruta";
    bar.setState(st);
    bar.setCpuPercent(23.0f);
    save(bar, file);
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws153c-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    const int desktopBefore = juce::Desktop::getInstance().getNumComponents();

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const std::string tag = density == Density::Touch ? "tactil" : "normal";
        const int w = density == Density::Touch ? 1920 : 1366;
        const int h = density == Density::Touch ? 1080 : 768;
        const auto file = [&](const char* name) { return out.getChildFile(juce::String(name) + "-" + tag + ".png"); };

        // 1. El contador de la barra en sus tres aspectos: 0 en gris, cortes antiguos y un corte reciente.
        {
            CutsSummary zero;
            zero.known = true;
            zero.since = since(SinceReason::Open, "20:58:02");
            saveBar(density, zero, file("10-barra-cero"));
            auto old = busySummary(3'600'000); // el último hace una hora
            old.last->wallTimeMs = kNow - 3'600'000;
            saveBar(density, old, file("11-barra-antiguo"));
            saveBar(density, busySummary(12'000), file("12-barra-reciente")); // hace 12 s: con relleno
            auto one = busySummary(5'000);
            one.total = 1;
            one.overload = 0;
            one.late = 1;
            one.driver = 0;
            saveBar(density, one, file("13-barra-un-corte"));
            // Barra estrecha: con cortes el contador sobrevive al estado; con 0 puede irse con él.
            for (const int narrow : {760, 960})
            {
                saveBar(density, busySummary(12'000),
                        file(("14-barra-estrecha-con-cortes-" + std::to_string(narrow)).c_str()), narrow);
                saveBar(density, zero, file(("15-barra-estrecha-con-cero-" + std::to_string(narrow)).c_str()), narrow);
            }
        }
        // 2. El panel con cortes sobre el Rack (el contador reciente, el panel anclado debajo).
        {
            Rig rig(density, w, h);
            rig.publish(busySummary(12'000), busyLog(12'000));
            rig.openPanel();
            save(*rig.rack, file("20-panel-con-cortes"));
        }
        // 3. El panel completo en una ventana alta (resumen, desglose, último, no cuentan, consejo e historial).
        {
            Rig rig(density, w, 2300);
            rig.publish(busySummary(12'000), busyLog(12'000));
            rig.openPanel();
            rig.rack->cutsPanel().setFilter(cuts::HistoryFilter::All);
            save(*rig.rack, file("21-panel-completo"));
            rig.rack->cutsPanel().selectHistoryRow(10);
            save(*rig.rack, file("22-panel-historial-detalle"));
        }
        // 4. Panel vacío, de un motor antiguo y con el audio parado.
        {
            Rig rig(density, w, h);
            CutsSummary zero;
            zero.known = true;
            zero.since = since(SinceReason::Open, "20:58:02");
            rig.publish(zero, {markEntry(1, CutEntryType::DeviceOpened, "20:58:02")});
            rig.openPanel();
            save(*rig.rack, file("23-panel-vacio"));
        }
        {
            Rig rig(density, w, h);
            rig.engine->injectXruns(4); // un motor anterior a WS-153: sólo el total
            rig.openPanel();
            save(*rig.rack, file("24-panel-motor-antiguo"));
        }
        // 5. El consejo según el dispositivo: Windows Audio compartido (no se aconseja subir el búfer) y
        // CoreAudio/ASIO.
        for (const auto& [name, backend] :
             {std::pair<const char*, const char*>{"25-consejo-windows-audio", "Windows Audio"},
              std::pair<const char*, const char*>{"26-consejo-asio", "ASIO"}})
        {
            juce::Component root;
            root.setSize(w, h);
            CortesPanel panel;
            root.addChildComponent(panel);
            panel.setBounds(root.getLocalBounds());
            panel.setStyle(ThemeMode::Dark, density, TextScale::Normal);
            panel.setClock([] { return kNow; });
            CortesContext ctx;
            ctx.backend = backend;
            ctx.engine = EngineState::Running;
            ctx.bufferSize = 128;
            ctx.bufferSizes = {64, 128, 256, 512};
            ctx.sampleRate = 48000.0;
            auto s = busySummary(12'000);
            s.late = 0;
            s.driver = 0;
            s.overload = 6;
            s.total = 6;
            panel.setState(s, ctx);
            CutsLog log;
            CutsLogReply reply;
            reply.entries = busyLog(12'000);
            reply.lastSeq = 11;
            cuts::mergeLog(log, reply);
            panel.setLog(log);
            panel.open({w - 330, 4, 150, density == Density::Touch ? 56 : 44});
            panel.scrollToAdvice(); // a 1366x768 el consejo queda fuera de la vista: se desplaza hasta él
            save(root, file(name));
        }
        // 6. La ayuda (WS-154) sobre «Poner a cero» del panel y sobre el contador.
        {
            Rig rig(density, w, h);
            rig.publish(busySummary(12'000), busyLog(12'000));
            rig.openPanel();
            if (auto* target = findHelp(*rig.rack, "cortes.reset"))
            {
                rig.rack->helpLayer().showFor(target);
            }
            save(*rig.rack, file("27-ayuda-poner-a-cero"));
        }
        {
            Rig rig(density, w, h);
            rig.publish(busySummary(12'000), busyLog(12'000));
            rig.rack->setHelpMode(true);
            if (auto* target = findHelp(*rig.rack, "topbar.xruns"))
                rig.rack->helpLayer().showFor(target);
            save(*rig.rack, file("28-modo-ayuda-contador"));
        }
        // 7. Con SHOW activo: el panel se abre, «Poner a cero» y «Exportar» siguen disponibles; el consejo avisa.
        {
            Rig rig(density, w, h);
            rig.publish(busySummary(12'000), busyLog(12'000));
            (void)rig.engine->setShowMode(true);
            rig.openPanel();
            save(*rig.rack, file("29-panel-con-show"));
        }
        // 8. Canales › Dispositivo con el contador «Cortes de audio: N · desde las 21:04» y «Poner a cero».
        {
            Rig rig(density, w, 1500);
            rig.publish(busySummary(12'000), busyLog(12'000));
            rig.rack->showMode(Mode::Channels);
            rig.rack->channelsView()->setTab(ChannelsTab::Device);
            save(*rig.rack, file("30-dispositivo"));
        }
    }
    const int desktopAfter = juce::Desktop::getInstance().getNumComponents();
    std::cout << "ventanas de escritorio antes/despues: " << desktopBefore << "/" << desktopAfter << "\n";
    return desktopBefore == desktopAfter ? 0 : 4;
}
