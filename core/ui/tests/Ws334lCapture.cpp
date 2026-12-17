// WS-334 (4c, escritorio): capturas SIN ventana de los textos que el motor de la ronda 4ab manda con `args` y causas y
// que la interfaz compone en su idioma: detalles de la carga de sesión, avisos de sesión que no abre, descripción y
// estado de E/S (avisos de dispositivo, motivo restaurado, cadencia), historial de cortes (`reasonCause`), avisos al
// guardar una plantilla (`chain.warning`) y la lista de avisos. Cada escena se pinta dos veces con el mismo binario:
// `-con-args` (el motor de la ronda 4ab) y `-sin-args` (un motor anterior: sólo el texto en español). En español los
// dos PNG deben ser idénticos; en inglés el primero sale compuesto y el segundo conserva el español del motor.
// Todo fuera del escritorio, sobre MockEngine y un enumerador falso: no roba el primer plano, no abre dispositivos de
// audio ni simula entrada. No forma parte de ctest; se lanza a mano. Idioma: BACKLINEDSP_TEST_LANG.
//
// El `message` en español de cada aviso se calcula aquí con el catálogo `es` del motor (el mismo texto que manda el
// motor, que ya está verificado frente a HEAD por los tests de la ronda 4ab); `args` son los que produce el motor.
//
// Uso: backlinedsp-ws334l-capture <directorio-de-salida>

#include "CaptureLanguage.h"
#include "CaptureSession.h"
#include "CaptureSource.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/CutsModel.h"
#include "backlinedsp/ui/rack/IoLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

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

const char* tagOf(bool withArgs)
{
    return withArgs ? "-con-args.png" : "-sin-args.png";
}

/// El texto en español que mandaría el motor: `engine.<canal>.<code>` con `args` y el catálogo `es`.
std::string esText(const std::string& key, const std::string& args)
{
    const std::string language(i18n::language());
    i18n::setLanguage("es");
    const auto text = i18n::trJson(key, args);
    i18n::setLanguage(language);
    if (!text)
    {
        std::cerr << "no se pudo componer " << key << "\n";
        std::exit(3);
    }
    return *text;
}

std::unique_ptr<MockEngine> loadMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!backlinedsp::ui::capture_lang::loadMockEngine(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits,
                                                       engine, error))
    {
        std::cerr << "no se pudo cargar el fixture: " << error << "\n";
        std::exit(2);
    }
    return engine;
}

// ---- piezas de `args` (las mismas formas que `engine_texts`) -------------------------------------------------------
const char* const kChannelVoz = R"({"args":{"form":"named","name":"Voz","number":1},"code":"session.label.channel"})";
const char* const kCueCancion =
    R"({"args":{"form":"named","name":"Canci\u00f3n","number":1},"code":"session.label.cue"})";
const char* const kPluginGateFull =
    R"({"args":{"channelName":"Voz","form":"namedInChannelNamed","name":"Gate","number":1},"code":"session.label.pluginLower"})";

struct EngineMsg
{
    std::string code;
    std::string args;
    std::string level;
    bool load;
};

std::string noticeMessage(const EngineMsg& n)
{
    return esText("engine.notice." + n.code, n.args);
}

CommandOutcome outcomeOf(const EngineMsg& n, bool withArgs, std::uint64_t loadId = 0)
{
    CommandOutcome o;
    o.type = "notice";
    o.result = CommandResult::NoChange;
    o.errorCode = n.code;
    o.message = noticeMessage(n);
    o.level = n.level;
    o.loadId = n.load ? loadId : 0;
    if (withArgs)
        o.args = n.args;
    return o;
}

AppShellOptions shellOptions()
{
    AppShellOptions options;
    options.animate = false;
    options.autoRefresh = false;
    return options;
}

// Los seis avisos de la carga que pide el encargo (§7, captura 1).
std::vector<EngineMsg> loadNotices()
{
    const std::string money = R"({"decimals":1,"number":6.0,"sign":"always"})";
    const std::string saved = R"({"decimals":1,"number":12.0,"sign":"always"})";
    return {
        {"session.gainOutOfRange",
         std::string(R"({"form":"above","loadedDb":)") + money + R"(,"maxDb":)" + money + R"(,"savedDb":)" + saved +
             R"(,"what":{"args":{"channel":)" + kChannelVoz + R"(},"code":"session.part.channelLevel"},"where":)" +
             kCueCancion + "}",
         "warning", true},
        {"session.chainOutGainRetired",
         R"({"a":{"args":{"amountDb":{"decimals":1,"number":-3.0,"sign":"always"},"channel":"Guitarra"},)"
         R"("code":"session.part.channelAmount"},"b":{"args":{"amountDb":{"decimals":1,"number":2.0,"sign":"always"},)"
         R"("channel":"ch3"},"code":"session.part.channelAmount"},"form":"two"})",
         "warning", true},
        {"session.invalidControl",
         R"({"binding":{"args":{"channel":1,"form":"midiChannel","kind":{"args":{"form":"cc"},)"
         R"("code":"session.control.midiKind"},"number":20},"code":"session.control.binding"},"form":"binding",)"
         R"("problem":{"args":{"form":"channel"},"code":"session.control.problem"}})",
         "warning", true},
        {"session.danglingReference",
         std::string(R"({"channel":)") + kChannelVoz +
             R"(,"form":"sendTap","from":{"args":{"form":"plugin","plugin":{"args":{"form":"named","name":"Gate"},)"
             R"("code":"session.label.pluginLower"}},"code":"session.endpoint.from"},"ids":"nd1, pl1"})",
         "warning", true},
        {"session.sidechainPort",
         std::string(R"({"channel":)") + kChannelVoz + R"(,"form":"send","ids":"nd2","plugin":)" + kPluginGateFull +
             "}",
         "warning", true},
        {"session.foreignDataKept",
         R"({"a":{"args":{"count":1},"code":"session.foreign.controlAssignments"},)"
         R"("b":{"args":{"count":1},"code":"session.foreign.routingPieces"},)"
         R"("c":{"args":{},"code":"session.foreign.otherSettings"},"form":"threeRouting"})",
         "warning", true},
    };
}

// Los seis avisos de la lista (§7, captura 6).
std::vector<EngineMsg> listNotices()
{
    return {
        {"audio.loopback",
         R"({"form":"measured","input":1,"latency":181,"latencyMs":{"decimals":2,"number":3.77},"output":1,)"
         R"("reportedInput":74,"reportedOutput":70,"undeclared":37})",
         "info", false},
        {"data.migrationPartial", R"({"files":"a.json, b.json, c.json","form":"more","more":4})", "warning", false},
        {"network.lanFailed", R"({"detail":"Address already in use","host":"0.0.0.0","port":9470})", "warning", false},
        {"audio.deviceMissing",
         R"({"cause":{"args":{"backend":"ASIO","device":"Interfaz de ejemplo","fallback":"Realtek"},)"
         R"("code":"device.outputSubstituted"}})",
         "warning", false},
        {"listen.unavailable", R"({"form":"missingChannels","outputs":"3, 4"})", "warning", false},
        {"session.originalCopyFailed", R"({"file":"show.backline"})", "warning", false},
    };
}

/// Enumerador falso: un tipo ASIO con dos interfaces; la primera se describe bien, pero con el aviso de que la salida
/// pedida no existe y se usa la del sistema (como lo manda el motor 4ab: `warnings` + `warningCauses`).
class SubstitutedLister final : public IDeviceLister
{
public:
    explicit SubstitutedLister(bool withCauses) : withCauses_(withCauses)
    {
    }
    std::vector<std::string> listBackends() override
    {
        return {"ASIO"};
    }
    AudioBackendDevices listDeviceNames(std::string_view backend) override
    {
        AudioBackendDevices n;
        n.backend = std::string(backend);
        n.inputs = {"Interfaz de ejemplo", "Otra interfaz"};
        n.outputs = n.inputs;
        return n;
    }
    AudioDeviceDescription describe(const AudioDeviceSetup& setup) override
    {
        AudioDeviceDescription d;
        d.backend = setup.backend;
        d.inputDevice = setup.inputDevice;
        d.outputDevice = setup.outputDevice;
        d.inputNames = {"In 1", "In 2"};
        d.outputNames = {"Out 1", "Out 2"};
        d.sampleRates = {44100.0, 48000.0};
        d.bufferSizes = {64, 128, 256};
        d.defaultSampleRate = 48000.0;
        d.defaultBufferSize = 128;
        d.method = DescribeMethod::DriverQuery;
        const std::string cause =
            R"({"code":"device.outputSubstituted","args":{"backend":"ASIO","device":"Volt","fallback":"Realtek"}})";
        d.warnings = {esText("engine.status.audio.deviceWarning", std::string(R"({"cause":)") + cause + "}")};
        if (withCauses_)
            d.warningCauses = {cause};
        return d;
    }

private:
    bool withCauses_;
};

void settle(RackView& rack)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (rack.busy() && std::chrono::steady_clock::now() < end)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (rack.ioView() != nullptr)
            rack.ioView()->refresh();
    }
    if (rack.ioView() != nullptr)
        rack.ioView()->refresh();
}

CutEntry markEntry(std::uint64_t seq, CutEntryType type, const std::string& device, const std::string& time)
{
    CutEntry e;
    e.seq = seq;
    e.type = type;
    e.backend = "ASIO";
    e.device = device;
    e.wallTime = time;
    e.wallTimeMs = static_cast<std::int64_t>(seq) * 1000;
    e.atMs = e.wallTimeMs;
    return e;
}

/// Una escena con un `AppShell` limpio. `body(shell, engine)` la prepara; luego se guarda.
template <typename Body> void shellScene(const juce::File& out, const juce::String& name, bool withArgs, Body&& body)
{
    auto engine = loadMock();
    backlinedsp::ui::capture_lang::CaptureSourceHolder source(*engine);
    AppShell shell(source.get(), shellOptions());
    shell.setSize(1280, 760);
    ShellInputs inputs{ConnectionStatus::Connected, true, {}};
    shell.setInputsProvider([&] { return inputs; });
    shell.refresh(0);
    body(shell, *engine);
    shell.refresh(2000);
    save(shell, out.getChildFile(name + tagOf(withArgs)));
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws334l-capture <directorio-de-salida>\n";
        return 2;
    }
    juce::ScopedJuceInitialiser_GUI init;
    backlinedsp::ui::capture_lang::applyCaptureLanguage();
    const juce::File out(juce::String::fromUTF8(argv[1]));

    for (const bool withArgs : {true, false})
    {
        // 1. Detalles de la carga (`LoadNotice::args`): «Ver detalles» con las seis líneas.
        shellScene(out, "01-carga-detalles", withArgs,
                   [&](AppShell& shell, MockEngine&)
                   {
                       for (const auto& n : loadNotices())
                           shell.showOutcome(outcomeOf(n, withArgs, 5));
                       shell.refresh(1000);
                       shell.runMenuCommand(MenuCommand::OpenLoadNotices);
                       shell.refresh(1500);
                   });

        // 2a. Sesión que no abre al arrancar: `session.openFailed` con `unknownFormat` (etiqueta del plugin).
        {
            const EngineMsg n{
                "session.openFailed",
                std::string(R"({"path":"C:/Shows/Gira.backline","reason":{"args":{"format":"xyz","plugin":)") +
                    R"({"args":{"channelName":"Voz","form":"namedInChannelNamed","name":"Gate","number":1},)" +
                    R"("code":"session.label.plugin"}},"code":"session.unknownFormat"}})",
                "warning", false};
            shellScene(out, "02a-sesion-no-abre-arranque", withArgs,
                       [&](AppShell& shell, MockEngine&)
                       {
                           shell.showOutcome(outcomeOf(n, withArgs));
                           shell.refresh(1000);
                           shell.openAlertList(); // el aviso persistente vive en la lista de avisos
                           shell.refresh(1500);
                       });
        }
        // 2b. «Abrir» falla: `session.io` con `invalidType` («expected a list but found number»).
        {
            const std::string args =
                R"({"form":"openFailed","reason":{"args":{"actual":{"args":{"form":"number"},"code":"session.type.actual"},)"
                R"("expected":{"args":{"form":"array"},"code":"session.type.expected"}},"code":"session.invalidType"}})";
            shellScene(out, "02b-abrir-falla-tipo", withArgs,
                       [&](AppShell& shell, MockEngine&)
                       {
                           CommandOutcome o;
                           o.type = "session.load";
                           o.result = CommandResult::Invalid;
                           o.errorCode = "session.io";
                           o.message = esText("engine.error.session.io", args);
                           if (withArgs)
                               o.args = args;
                           shell.showOutcome(o);
                       });
        }

        // 3a. E/S: la descripción de una interfaz trae el aviso `device.outputSubstituted` (descripción y estado).
        {
            auto engine = loadMock();
            RackViewOptions options;
            options.animate = false;
            backlinedsp::ui::capture_lang::CaptureSourceHolder source(*engine);
            RackView view(source.get(), options);
            view.setSize(1366, 768);
            view.setDeviceScanner(
                std::make_shared<DeviceScanner>([withArgs]() -> std::unique_ptr<IDeviceLister>
                                                { return std::make_unique<SubstitutedLister>(withArgs); }));
            view.runAction("view:io");
            settle(view);
            view.runAction("io:backend:ASIO");
            settle(view);
            view.runAction("io:pick:Interfaz de ejemplo");
            settle(view);
            view.runAction("io:scroll:0");
            save(view, out.getChildFile(juce::String("03a-io-aviso-dispositivo") + tagOf(withArgs)));
        }
        // 3b y 3c. E/S: el estado con `lastError` = `device.restoreFailed` y con `device.cadenceFailed` (87,5 %).
        {
            struct Status
            {
                const char* file;
                const char* cause;
            };
            const Status statuses[] = {
                {"03b-io-restauracion-fallida",
                 R"({"code":"device.restoreFailed","args":{"cause":"el driver se quedó colgado","restoreCause":"el driver se quedó colgado"}})"},
                {"03c-io-cadencia",
                 R"({"code":"device.cadenceFailed","args":{"deliveredPct":{"decimals":1,"number":87.5},"size":64}})"},
            };
            for (const auto& status : statuses)
            {
                auto engine = loadMock();
                RackViewOptions options;
                options.animate = false;
                backlinedsp::ui::capture_lang::CaptureSourceHolder source(*engine);
                RackView view(source.get(), options);
                view.setSize(1366, 768);
                view.runAction("view:io");
                const auto text =
                    esText("engine.status.audio.lastError", std::string(R"({"cause":)") + status.cause + "}");
                engine->setIoLastError(text, withArgs ? status.cause : "");
                engine->update(0.1);
                save(view, out.getChildFile(juce::String(status.file) + tagOf(withArgs)));
            }
        }

        // 4. Historial de cortes: una fila `deviceLost` con `reasonCause`.
        {
            auto engine = loadMock();
            RackViewOptions options;
            options.animate = false;
            backlinedsp::ui::capture_lang::CaptureSourceHolder source(*engine);
            RackView view(source.get(), options);
            view.setSize(1366, 1400);
            view.setVisible(true);
            const std::int64_t now = 1'800'000'000'000;
            view.cutsPanel().setClock([now] { return now; });
            engine->setCutsNow(now, "2026-12-11T21:30:00.000+01:00");
            const std::string cause = R"({"code":"device.rateUnsupported","args":{"rate":22050}})";
            auto lost = markEntry(2, CutEntryType::DeviceLost, "Focusrite USB ASIO", "21:07:42");
            lost.reason = esText("engine.status.audio.lastError", std::string(R"({"cause":)") + cause + "}");
            if (withArgs)
                lost.reasonCause = cause;
            engine->injectCutsLog({markEntry(1, CutEntryType::DeviceOpened, "Focusrite USB ASIO", "21:00:02"), lost,
                                   markEntry(3, CutEntryType::DeviceRestored, "Focusrite USB ASIO", "21:07:55")});
            CutsSummary summary;
            summary.known = true;
            engine->injectCuts(summary);
            view.showMode(Mode::Rack);
            view.topBar().cutsCounter().onClick();
            view.cutsPanel().setFilter(cuts::HistoryFilter::All);
            save(view, out.getChildFile(juce::String("04-cortes-dispositivo-perdido") + tagOf(withArgs)));
        }

        // 5. Plantillas: guardar con el aviso `chain.exportNoState` (sin el prefijo «plugin.noState:» en inglés).
        {
            auto engine = loadMock();
            const auto tmp = std::filesystem::path(argv[1]) / (withArgs ? "tmp-plantillas-con" : "tmp-plantillas-sin");
            std::filesystem::create_directories(tmp);
            AppShellOptions options = shellOptions();
            backlinedsp::ui::capture_lang::CaptureSourceHolder source(*engine);
            AppShell shell(source.get(), options);
            shell.setSize(1400, 860);
            shell.rack().setPluginLibrary(engine.get(), tmp / "datos");
            shell.refresh(1000);
            auto& rack = shell.rack();
            rack.runAction("tplopen:ch2"); // Gate y Comp (VST3 sin estado capturado): `chain.exportNoState`
            rack.templateEntryPanel()->setName(juce::String::fromUTF8("Voz 2 \xC2\xB7 base"));
            engine->setChainWarningCausesPublished(withArgs); // sin args: un motor anterior, avisos sin causas
            rack.templateEntryPanel()->submit();
            shell.refresh(1500);
            save(shell, out.getChildFile(juce::String("05-plantilla-aviso") + tagOf(withArgs)));
        }

        // 6. Lista de avisos: los seis de la captura 6.
        shellScene(out, "06-lista-avisos", withArgs,
                   [&](AppShell& shell, MockEngine&)
                   {
                       for (const auto& n : listNotices())
                           shell.showOutcome(outcomeOf(n, withArgs));
                       shell.refresh(1000);
                       shell.openAlertList();
                       shell.refresh(1500);
                   });
    }
    return 0;
}
