// WS-190 (parte b): capturas SIN ventana del panel de cortes (pestañas «Cortes» y «Procesos») y de la paleta de órdenes
// dentro de la ventana principal (AppShell, sobre MockEngine con procesos inventados), en Normal y Táctil, para
// compararlas píxel a píxel ANTES y DESPUÉS del enchufe de la interfaz (ADR-0015, I1): el usuario debe ver lo mismo.
// El mismo archivo se compila contra el árbol anterior al enchufe (sin `extension/UiExtension.h`) y contra el nuevo
// (la app registra la extensión «Procesos»): la única diferencia es esa línea. Nunca se crea una ventana de escritorio,
// no se abre ningún dispositivo de audio y no se simula entrada. Uso: backlinedsp-ws190b-capture <directorio>.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/CortesPanel.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#if __has_include("backlinedsp/ui/extension/UiExtension.h")
#include "backlinedsp/ui/extension/UiExtension.h"
#define WS190B_AFTER 1
#else
#define WS190B_AFTER 0
#endif

#include <functional>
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

#if WS190B_AFTER
/// Vista de demostración: un bloque con texto, para ver dónde cae la vista de una extensión y cómo se ve atenuada.
class DemoView final : public ext::ExtensionView
{
public:
    int layoutFor(int width) override
    {
        (void)width;
        return metrics().ctl * 6;
    }
    void paint(juce::Graphics& g) override
    {
        g.setColour(colour(tokens().surface2));
        g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(static_cast<float>(metrics().margin)),
                               static_cast<float>(metrics().radiusCard));
        g.setColour(colour(tokens().fg));
        g.setFont(font(TypeRole::Body));
        g.drawFittedText(ws("Vista de la extensión de demostración"), getLocalBounds().reduced(metrics().margin * 2),
                         juce::Justification::centred, 2);
    }
};

/// Extensión de demostración en el estado que se pida (la app decidiría el estado por la licencia; core/ui no lo sabe).
class DemoExtension final : public ext::UiExtension
{
public:
    DemoExtension(ext::Availability state, bool readOnly) : state_(state), readOnly_(readOnly)
    {
    }
    [[nodiscard]] std::string_view id() const noexcept override
    {
        return "demo";
    }
    [[nodiscard]] ext::Availability availability() const noexcept override
    {
        return state_;
    }
    [[nodiscard]] ext::LockInfo lockInfo() const override
    {
        return {"Función de ejemplo bloqueada", "Esta instalación no tiene permiso para usarla (motivo de ejemplo).",
                "Pedir permiso…", "demo.pedir"};
    }
    std::vector<ext::CutsTabContribution> cutsTabs() override
    {
        ext::CutsTabContribution tab;
        tab.id = "demo.tab";
        tab.title = "Demostración";
        tab.accessibleName = "Pestaña de la extensión de demostración";
        tab.readOnlyWhenLocked = readOnly_;
        tab.create = [](ext::ExtensionContext&) -> std::unique_ptr<ext::ExtensionView>
        { return std::make_unique<DemoView>(); };
        return {std::move(tab)};
    }
    std::vector<ext::PaletteContribution> paletteCommands() override
    {
        ext::PaletteContribution command;
        command.id = "demo.open";
        command.title = "Abrir la extensión de demostración";
        command.readOnlyWhenLocked = readOnly_;
        command.run = [](ext::ExtensionContext& context) { context.openCutsPanel("demo.tab"); };
        return {std::move(command)};
    }

private:
    ext::Availability state_;
    bool readOnly_;
};
#endif

struct ShellRig
{
    ShellRig(Density d, ThemeMode theme, int width, int height, bool connected = true,
             const std::function<void(AppShellOptions&)>& tweak = {})
    {
        std::string error;
        if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                  error))
        {
            std::cerr << "No se pudo cargar el fixture: " << error << "\n";
            std::exit(2);
        }
        (void)connected;
        AppShellOptions o;
        o.density = d;
        o.theme = theme;
        o.animate = false;
        o.autoRefresh = false;
        // WS-261: «Procesos» es de la edición de pago y ya no la registra ninguna app de core; sus capturas están en
        // los tests de esa edición.
        if (tweak)
            tweak(o);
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

#if WS190B_AFTER
/// `--estados`: la extensión de demostración en cada estado, en el panel de cortes y en la paleta de órdenes.
void captureStates(const juce::File& out)
{
    const struct
    {
        const char* name;
        ext::Availability state;
        bool readOnly;
    } states[] = {{"available", ext::Availability::Available, false},
                  {"locked", ext::Availability::Locked, false},
                  {"locked-sololectura", ext::Availability::Locked, true},
                  {"hidden", ext::Availability::Hidden, false}};
    for (const auto density : {Density::Normal, Density::Touch})
    {
        const std::string tag = density == Density::Touch ? "tactil" : "normal";
        for (const auto& st : states)
        {
            const auto tweak = [&](AppShellOptions& o)
            { o.extensions.push_back(std::make_shared<DemoExtension>(st.state, st.readOnly)); };
            {
                ShellRig rig(density, ThemeMode::Dark, 1366, 768, true, tweak);
                rig.shell->rack().topBar().cutsCounter().onClick();
                rig.shell->rack().cutsPanel().setTab("demo.tab");
                rig.tick();
                save(*rig.shell, out.getChildFile(juce::String("05-estado-") + st.name + "-" + tag + ".png"));
            }
            {
                ShellRig rig(density, ThemeMode::Dark, 1366, 768, true, tweak);
                rig.shell->openPalette();
                rig.shell->palette().setQuery("demostr");
                save(*rig.shell, out.getChildFile(juce::String("05-paleta-") + st.name + "-" + tag + ".png"));
            }
        }
    }
}
#endif

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws190b-capture <directorio>\n";
        return 2;
    }
    const juce::File out(juce::String::fromUTF8(argv[1]));
#if WS190B_AFTER
    if (argc > 2 && std::string(argv[2]) == "--estados")
    {
        captureStates(out);
        return 0;
    }
#endif
    std::cout << (WS190B_AFTER ? "modo: con la extension Procesos registrada\n" : "modo: arbol anterior al enchufe\n");

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const std::string tag = density == Density::Touch ? "tactil" : "normal";
        const auto file = [&](const char* name) { return out.getChildFile(juce::String(name) + "-" + tag + ".png"); };
        constexpr int w = 1366;
        constexpr int h = 768;

        // 1. El panel de cortes (pestaña «Cortes») abierto desde el contador de la barra.
        {
            ShellRig rig(density, ThemeMode::Dark, w, h);
            rig.shell->rack().topBar().cutsCounter().onClick();
            save(*rig.shell, file("40-panel-cortes"));
        }
        // 2. El historial con el detalle de un corte (la frase de procesos).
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
    }
    return 0;
}
