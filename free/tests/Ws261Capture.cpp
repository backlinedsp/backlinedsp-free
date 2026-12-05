// WS-261 (parte c de WS-190): capturas SIN ventana de lo que cambia en la edición Free al llevarse «Procesos» a la Pro:
// el panel de cortes, el detalle de un corte, la paleta de órdenes y Ajustes › Datos y sesión (sección «Versiones»), en
// Normal y Táctil. El mismo archivo se compila contra el árbol anterior (donde `ProcessesExtension` vive en core/ui y
// la registra la Free) y contra el nuevo (sin pestaña, sin entrada de paleta, sin frase y con la línea sobre la Pro):
// la única diferencia son esas dos líneas. Nunca se crea una ventana de escritorio, no se abre ningún dispositivo de
// audio y no se simula entrada. Uso: backlinedsp-ws261-capture <directorio>.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/CortesPanel.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#if __has_include("backlinedsp/ui/extension/ProcessesExtension.h")
#include "backlinedsp/ui/extension/ProcessesExtension.h"
#define WS261_BEFORE 1
#else
#define WS261_BEFORE 0
#endif

#if __has_include("EditionNote.h")
#include "EditionNote.h"
#define WS261_HAS_NOTE 1
#else
#define WS261_HAS_NOTE 0
#endif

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

ProcessInfo proc(const char* name, std::int64_t pid, double cpu, double mb, bool self = false)
{
    ProcessInfo p;
    p.name = name;
    p.pid = pid;
    p.cpuPercent = cpu;
    p.memoryMb = mb;
    p.self = self;
    return p;
}

std::vector<ProcessInfo> fakeProcesses()
{
    return {proc("programa-a.exe", 100, 28.4, 812.0),
            proc("programa-b.exe", 200, 19.0, 2300.0),
            proc("backlinedsp-prueba.exe", 300, 12.0, 420.0, true),
            proc("programa-c.exe", 400, 6.2, 150.0),
            proc("programa-d.exe", 500, 3.0, 64.0),
            proc("programa-e.exe", 600, 1.5, 3100.0)};
}

CutEntry cutEntry(std::uint64_t seq, CutKind kind, std::int64_t agoMs, const char* time, std::vector<CutProcess> top,
                  double valueMs = 23.0)
{
    CutEntry e;
    e.seq = seq;
    e.type = CutEntryType::Cut;
    e.kind = kind;
    e.source = "callback";
    e.valueMs = valueMs;
    e.periodMs = 2.667;
    e.msSinceStreamStart = 220'000.0;
    e.atMs = kNow - agoMs;
    e.wallTimeMs = kNow - agoMs;
    e.wallTime = std::string("2026-11-12T") + time + ".000+01:00";
    e.topProcesses = std::move(top);
    return e;
}

CutEntry markEntry(std::uint64_t seq, CutEntryType type, const char* time)
{
    CutEntry e;
    e.seq = seq;
    e.type = type;
    e.wallTime = std::string("2026-11-12T") + time + ".000+01:00";
    e.wallTimeMs = kNow - 1'000'000;
    e.device = "Interfaz de ejemplo";
    e.backend = "ASIO";
    e.sampleRate = 48000.0;
    e.bufferSize = 128;
    e.reason = "user";
    return e;
}

CutsSummary summary()
{
    CutsSummary s;
    s.known = true;
    s.overload = 1;
    s.late = 3;
    s.total = 4;
    CutsSince since;
    since.wallTimeMs = kNow - 600'000;
    since.wallTime = "2026-11-12T21:04:10.000+01:00";
    since.reason = SinceReason::User;
    s.since = since;
    s.last = cutEntry(8, CutKind::Late, 12'000, "21:07:42", {{"programa-a.exe", 33.0}});
    s.lastSeq = 8;
    return s;
}

std::vector<CutEntry> log()
{
    return {
        markEntry(5, CutEntryType::Reset, "21:04:10"),
        cutEntry(6, CutKind::Late, 400'000, "21:05:02", {{"programa-a.exe", 28.0}, {"programa-b.exe", 19.0}}),
        cutEntry(7, CutKind::Overload, 300'000, "21:06:12", {{"programa-a.exe", 35.0}, {"programa-c.exe", 9.0}}, 44.0),
        cutEntry(8, CutKind::Late, 12'000, "21:07:42", {{"programa-a.exe", 33.0}})};
}

struct ShellRig
{
    ShellRig(Density d, ThemeMode theme, int width, int height)
    {
        std::string error;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                  error))
        {
            std::cerr << "No se pudo cargar el fixture: " << error << "\n";
            std::exit(2);
        }
        AppShellOptions o;
        o.density = d;
        o.theme = theme;
        o.animate = false;
        o.autoRefresh = false;
#if WS261_BEFORE
        o.extensions = {std::make_shared<ProcessesExtension>()}; // lo que registraba la Free antes de la tarea c
#endif
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(width, height);
        shell->setTextFocusProbe([] { return false; });
        shell->setVisible(true);
        shell->refresh(now);
        shell->rack().topBar().setClock([] { return kNow; });
        shell->rack().cutsPanel().setClock([] { return kNow; });
        engine->setCutsNow(kNow, "2026-11-12T21:30:00.000+01:00");
        AudioDeviceInfo device;
        device.backend = "ASIO";
        device.name = "Interfaz de ejemplo";
        device.inputNames = {"In 1", "In 2"};
        device.outputNames = {"Out 1", "Out 2"};
        device.sampleRates = {44100.0, 48000.0};
        device.bufferSizes = {64, 128, 256, 512};
        device.defaultSampleRate = 48000.0;
        device.defaultBufferSize = 128;
        (void)engine->selectAudioDevice(device);
        engine->injectProcessList(fakeProcesses(), 41.0, "2026-11-12T21:07:44.000+01:00");
        engine->injectCutsLog(log());
        engine->injectCuts(summary());
        SettingsInfo info;
        info.dataDir = "C:/Users/ejemplo/AppData/Local/BacklineDSP";
        info.appVersion = "1.0.0-beta.28";
        info.engineVersion = "1.0.0-beta.28";
        info.noticesPath = "C:/Program Files/BacklineDSP/THIRD_PARTY_NOTICES.md";
#if WS261_HAS_NOTE
        info.editionNote = std::string(backlinedsp::free_app::kProEditionNote); // lo que pasa free/app
#endif
        shell->setSettingsInfo(info);
        tick();
    }
    void tick()
    {
        now += 100;
        shell->refresh(now);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    juce::uint32 now = 1000;
};
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws261-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
    std::cout << (WS261_BEFORE ? "modo: arbol anterior (Procesos en core/ui, registrada por la Free)\n"
                               : "modo: Free sin Procesos\n");
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const std::string tag = density == Density::Touch ? "tactil" : "normal";
        const auto file = [&](const char* name) { return out.getChildFile(juce::String(name) + "-" + tag + ".png"); };
        constexpr int w = 1366;
        constexpr int h = 768;

        // 1. El panel de cortes abierto desde el indicador de la barra.
        {
            ShellRig rig(density, ThemeMode::Dark, w, h);
            rig.shell->rack().topBar().cutsCounter().onClick();
            save(*rig.shell, file("40-panel-cortes"));
        }
        // 2. El historial con el detalle de un corte (la frase de procesos, sólo antes).
        {
            ShellRig rig(density, ThemeMode::Dark, w, 2300);
            rig.shell->rack().topBar().cutsCounter().onClick();
            auto& panel = rig.shell->rack().cutsPanel();
            panel.setFilter(cuts::HistoryFilter::All);
            panel.selectHistoryRow(6);
            save(*rig.shell, file("41-panel-cortes-historial"));
        }
        // 3. La paleta de órdenes: lista completa y filtrada por «proc».
        {
            ShellRig rig(density, ThemeMode::Dark, w, h);
            rig.shell->openPalette();
            save(*rig.shell, file("42-paleta"));
            rig.shell->palette().setQuery("proc");
            save(*rig.shell, file("43-paleta-proc"));
        }
#if WS261_BEFORE
        // 4. Elegir «Procesos del equipo» en la paleta (sólo existe antes de la tarea c en la Free).
        {
            ShellRig rig(density, ThemeMode::Dark, w, 1500);
            rig.shell->openPalette();
            rig.shell->palette().setQuery("proc");
            (void)rig.shell->palette().runSelected();
            rig.tick();
            save(*rig.shell, file("44-procesos-desde-paleta"));
        }
#endif
        // 5. Ajustes › Datos y sesión, hasta el final (sección «Versiones»).
        {
            ShellRig rig(density, ThemeMode::Dark, w, h);
            rig.shell->openSettings(SettingsSection::Data);
            rig.tick();
            rig.shell->settings().scrollToEnd();
            rig.tick();
            save(*rig.shell, file("46-ajustes-datos-versiones"));
        }
    }
    return 0;
}
