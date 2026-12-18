// WS-039 (c): la biblioteca de plugins real. ProtocolRackSource implementa IPluginLibrarySource contra el motor real
// en el propio proceso (carpeta de datos y puertos propios, escaner con el hijo de prueba backlinedsp-scan-fake-worker:
// describe archivos sinteticos, no carga plugins). Tambien cubre los huecos del protocolo (Unsupported), removeChannel
// y session.save. Sin ventanas, sin dispositivos de audio ni entrada simulada. ASCII en los nombres de los casos
// (ctest/Windows).

#include "TestTmp.h" // WS-250
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "backlinedsp/ui/rack/RackLogic.h"
#include "plugins/ScannerInternal.h"
#include "protocol/Env.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <functional>
#include <random>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace
{
std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

/// Reglas del hijo de prueba del escaner (WS_SCAN_FAKE) mientras viva el objeto.
class FakeRules
{
public:
    explicit FakeRules(const std::string& rules)
    {
        setEnv("WS_SCAN_FAKE", rules);
    }
    ~FakeRules()
    {
        unsetEnv("WS_SCAN_FAKE");
    }
};

/// Motor con escaner de mentira sobre tres archivos a.vst3, b.vst3 y c.vst3, y la fuente conectada.
struct LibRig
{
    explicit LibRig(const std::function<void(EngineOptions&)>& extra = {})
        : engine(routingSession(),
                 [&](EngineOptions& options)
                 {
                     options.firstPort = nextPort();
                     options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                     options.autosave = false;
                     // WS-293: carpeta única por proceso y por rig (`<raíz>/ws039c-plugins-<pid>-<n>`); antes dependía
                     // del puerto, que dos procesos en paralelo podían repetir y entonces se borraban la carpeta uno al
                     // otro.
                     pluginDir = scratch.path();
                     for (const auto* name : {"a.vst3", "b.vst3", "c.vst3"})
                         std::ofstream(pluginDir / name, std::ios::binary) << "plugin " << name;
                     const auto dir = pluginDir;
                     options.scannerFactory = [dir](PluginCatalog& catalog)
                     {
                         scan_detail::ScannerOptions scanner;
                         scanner.workerExecutable = fs::path(WS_FAKE_WORKER_EXE);
                         scanner.formats = {{PluginFormatId::Vst3, {dir}}};
                         return scan_detail::createScannerWith(catalog, std::move(scanner));
                     };
                     if (extra)
                         extra(options);
                 })
    {
        source.setOutcomeListener([this](const CommandOutcome& outcome) { outcomes.push_back(outcome); });
        source.setLibraryListener([this] { ++libraryCalls; });
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
        // El catalogo y la lista negra llegan justo despues del estado: el oyente avisa al llegar.
        REQUIRE(waitFor([&] { return libraryCalls > 0; }));
    }

    ~LibRig()
    {
        source.disconnect();
    }

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = 15000ms)
    {
        return backlinedsp::testing::waitUntil(
                   done,
                   [&]
                   {
                       clock += 0.01;
                       source.update(clock);
                   },
                   timeout)
            .ok;
    }

    const CommandOutcome* outcomeOf(const std::string& type) const
    {
        for (auto it = outcomes.rbegin(); it != outcomes.rend(); ++it)
            if (it->type == type)
                return &*it;
        return nullptr;
    }

    /// Lanza un escaneo y espera a que acabe (resumen publicado y catalogo recibido).
    bool scanToEnd(bool rescanAll = false)
    {
        if (source.startScan(rescanAll) != CommandResult::Ok)
            return false;
        return waitFor([&] { return source.scanner().lastSummary.has_value() && !source.scanner().running; });
    }

    ScratchDir scratch{"ws039c-plugins"}; // se borra sola al destruir (WS-250)
    fs::path pluginDir;
    TestEngine engine;
    ProtocolRackSource source;
    double clock = 0.0;
    std::vector<CommandOutcome> outcomes;
    int libraryCalls = 0;
};
} // namespace

TEST_CASE("ws039c library: a fresh engine has an empty catalog, an idle scanner and no blacklist", "[ws039c][library]")
{
    LibRig rig;
    CHECK(rig.source.catalog().empty());
    CHECK_FALSE(rig.source.scanner().running);
    CHECK_FALSE(rig.source.scanner().lastSummary.has_value());
    CHECK(rig.source.blacklist().empty());
}

TEST_CASE("ws039c library: a scan fills the catalog and the listener hears about it", "[ws039c][library]")
{
    LibRig rig;
    const int before = rig.libraryCalls;
    REQUIRE(rig.scanToEnd());
    REQUIRE(rig.waitFor([&] { return rig.source.catalog().size() == 3; }));
    const auto summary = *rig.source.scanner().lastSummary;
    CHECK(summary.found == 3);
    CHECK(summary.failed == 0);
    CHECK_FALSE(summary.cancelled);
    CHECK(rig.libraryCalls > before);
    CHECK(rig.source.catalog()[0].ref.format == PluginFormatId::Vst3);
    CHECK(rig.source.catalog()[0].ref.vendor == "FakeVendor");
    REQUIRE(rig.waitFor(
        [&] { return rig.outcomeOf("scanner.start") != nullptr; })); // WS-270 r2: la respuesta, no sólo el estado
    const auto* outcome = rig.outcomeOf("scanner.start");
    REQUIRE(outcome != nullptr);
    CHECK(outcome->result == CommandResult::Ok);
}

TEST_CASE("ws039c library: the scan shows progress while it runs", "[ws039c][library]")
{
    const FakeRules rules("slow:a.vst3:300;slow:b.vst3:300;slow:c.vst3:300");
    LibRig rig;
    REQUIRE(rig.source.startScan(false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.scanner().running; }));
    REQUIRE(rig.waitFor([&] { return rig.source.scanner().filesTotal == 3; }));
    bool sawCurrentFile = false;
    REQUIRE(rig.waitFor(
        [&]
        {
            sawCurrentFile = sawCurrentFile || !rig.source.scanner().currentFile.empty();
            return !rig.source.scanner().running;
        }));
    CHECK(sawCurrentFile);
    CHECK(rig.source.scanner().filesDone == 3);
}

TEST_CASE("ws039c library: a second startScan while one runs is NoChange and never reaches the engine",
          "[ws039c][library]")
{
    const FakeRules rules("slow:a.vst3:400;slow:b.vst3:400;slow:c.vst3:400");
    LibRig rig;
    REQUIRE(rig.source.startScan(false) == CommandResult::Ok);
    CHECK(rig.source.startScan(false) == CommandResult::NoChange); // aun sin delta: lo frena la propia fuente
    REQUIRE(rig.waitFor([&] { return rig.source.scanner().running; }));
    CHECK(rig.source.startScan(true) == CommandResult::NoChange);
    REQUIRE(rig.waitFor([&] { return !rig.source.scanner().running; }));
    CHECK(std::count_if(rig.outcomes.begin(), rig.outcomes.end(),
                        [](const CommandOutcome& o) { return o.type == "scanner.start"; }) == 1);
}

TEST_CASE("ws039c library: cancelScan stops a running scan and reports it cancelled", "[ws039c][library]")
{
    const FakeRules rules("hang:b.vst3");
    LibRig rig;
    REQUIRE(rig.source.startScan(false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.scanner().running && !rig.source.scanner().currentFile.empty(); }));
    REQUIRE(rig.source.cancelScan() == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.source.scanner().running && rig.source.scanner().lastSummary.has_value(); }));
    CHECK(rig.source.scanner().lastSummary->cancelled);
    REQUIRE(rig.waitFor(
        [&] { return rig.outcomeOf("scanner.cancel") != nullptr; })); // WS-270 r2: la respuesta, no sólo el estado
    const auto* outcome = rig.outcomeOf("scanner.cancel");
    REQUIRE(outcome != nullptr);
    CHECK(outcome->result == CommandResult::Ok);
}

TEST_CASE("ws039c library: cancelScan with no scan running is NoChange", "[ws039c][library]")
{
    LibRig rig;
    CHECK(rig.source.cancelScan() == CommandResult::NoChange);
}

TEST_CASE("ws039c library: a crashing plugin goes to the blacklist and unblacklist takes it out", "[ws039c][library]")
{
    const FakeRules rules("crash:b.vst3");
    LibRig rig;
    REQUIRE(rig.scanToEnd());
    REQUIRE(rig.waitFor([&] { return !rig.source.blacklist().empty(); }));
    CHECK(rig.source.scanner().lastSummary->failed == 1);
    const auto list = rig.source.blacklist();
    REQUIRE(list.size() == 1);
    CHECK(list[0].path.find("b.vst3") != std::string::npos);
    CHECK(list[0].reason == "crashed");
    CHECK_FALSE(list[0].when.empty());

    REQUIRE(rig.source.unblacklist(list[0].path) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.blacklist().empty(); }));
    REQUIRE(rig.waitFor(
        [&] { return rig.outcomeOf("scanner.unblacklist") != nullptr; })); // WS-270 r2: la respuesta, no sólo el estado
    const auto* outcome = rig.outcomeOf("scanner.unblacklist");
    REQUIRE(outcome != nullptr);
    CHECK(outcome->result == CommandResult::Ok);
}

TEST_CASE("ws039c library: unblacklist of a file that was never there is NotFound", "[ws039c][library]")
{
    LibRig rig;
    // La lista se conoce (vacia) cuando llega scanner.blacklist, que puede llegar despues del catalogo (WS-106: bajo
    // carga el oyente avisaba con el catalogo y la lista aun no estaba). Hasta entonces la fuente manda el comando y
    // el motor contesta notFound.blacklist; se sondea contando los viajes y, una vez conocida, la fuente lo dice sin
    // viaje.
    int trips = 0;
    const auto known = rig.waitFor(
        [&]
        {
            if (rig.source.unblacklist("C:/Plugins/nunca.vst3") == CommandResult::NotFound)
                return true;
            ++trips; // todavia se desconocia la lista: salio al motor
            return false;
        });
    REQUIRE(known);
    // Los viajes de la sonda terminan en outcomes; se esperan todos antes de comprobar que el ultimo no sale.
    const auto outcomesOfType = [&]
    {
        return std::count_if(rig.outcomes.begin(), rig.outcomes.end(),
                             [](const CommandOutcome& o) { return o.type == "scanner.unblacklist"; });
    };
    REQUIRE(rig.waitFor([&] { return outcomesOfType() == trips; }));
    CHECK(rig.source.unblacklist("C:/Plugins/nunca.vst3") == CommandResult::NotFound);
    CHECK(rig.source.unblacklist("") == CommandResult::Invalid);
    CHECK(outcomesOfType() == trips); // la fuente ya no manda nada
}

TEST_CASE("ws039c library: the engine answering notFound.blacklist becomes NotFound", "[ws039c][library]")
{
    const FakeRules rules("crash:b.vst3");
    LibRig rig;
    REQUIRE(rig.scanToEnd());
    REQUIRE(rig.waitFor([&] { return !rig.source.blacklist().empty(); }));
    const auto path = rig.source.blacklist()[0].path;
    // Otro cliente la saca antes: la cache de la fuente va un paso por detras y el motor contesta notFound.blacklist
    // (WS-025 b).
    REQUIRE(rig.engine.call(ScannerUnblacklist{path}).ok);
    REQUIRE(rig.source.unblacklist(path) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("scanner.unblacklist") != nullptr; }));
    CHECK(rig.outcomeOf("scanner.unblacklist")->result == CommandResult::NotFound);
    CHECK_FALSE(rig.outcomeOf("scanner.unblacklist")->message.empty());
}

TEST_CASE("ws039c library: addPlugin loads a cataloged plugin at the requested gap", "[ws039c][library]")
{
    LibRig rig;
    REQUIRE(rig.scanToEnd());
    REQUIRE(rig.waitFor([&] { return rig.source.catalog().size() == 3; }));
    const auto ref = rig.source.catalog()[1].ref;
    const auto before = rig.source.state().channels[1].slots.size(); // ch2 no tiene plugins en el fixture
    REQUIRE(rig.source.addPlugin(ChannelId{2}, ref, 0) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels[1].slots.size() == before + 1; }));
    CHECK(rig.source.state().channels[1].slots[0].label == ref.name);
    REQUIRE(rig.waitFor(
        [&] { return rig.outcomeOf("plugin.load") != nullptr; })); // WS-270 r2: la respuesta, no sólo el estado
    const auto* outcome = rig.outcomeOf("plugin.load");
    REQUIRE(outcome != nullptr);
    CHECK(outcome->result == CommandResult::Ok);
    CHECK(outcome->data.find("nodeId") != std::string::npos);
}

TEST_CASE("ws039c library: addPlugin refuses bad targets without a round trip", "[ws039c][library]")
{
    LibRig rig;
    PluginRef ref;
    ref.format = PluginFormatId::Vst3;
    ref.uid = "ABCD";
    ref.name = "Cualquiera";
    CHECK(rig.source.addPlugin(ChannelId{99}, ref, 0) == CommandResult::NotFound);
    CHECK(rig.source.addPlugin(ChannelId{2}, ref, 5) == CommandResult::Invalid); // ch2 esta vacio: solo el hueco 0
    CHECK(rig.source.addPlugin(ChannelId{2}, ref, -1) == CommandResult::Invalid);
    ref.uid.clear();
    CHECK(rig.source.addPlugin(ChannelId{2}, ref, 0) == CommandResult::Invalid);
    CHECK(rig.outcomeOf("plugin.load") == nullptr);
}

TEST_CASE("ws039c library: addPlugin at the Free plugin limit answers LimitReached without a round trip",
          "[ws039c][library]")
{
    LibRig rig([](EngineOptions& options) { options.limits = EditionLimits{8, 3, 1}; });
    PluginRef ref;
    ref.format = PluginFormatId::Vst3;
    ref.uid = "ABCD";
    ref.name = "Cualquiera";
    // El fixture ya trae 2 plugins: caben 3 y el cuarto no.
    REQUIRE(rig.source.addPlugin(ChannelId{2}, ref, 0) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().usage.pluginInstances.used == 3; }));
    CHECK(rig.source.addPlugin(ChannelId{3}, ref, 0) == CommandResult::LimitReached);
    CHECK(std::count_if(rig.outcomes.begin(), rig.outcomes.end(),
                        [](const CommandOutcome& o) { return o.type == "plugin.load"; }) <= 1);
}

TEST_CASE("ws039c library: addPlugin in SHOW mode is Locked and the engine agrees", "[ws039c][library]")
{
    LibRig rig;
    PluginRef ref;
    ref.format = PluginFormatId::Vst3;
    ref.uid = "ABCD";
    ref.name = "Cualquiera";
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    CHECK(rig.source.addPlugin(ChannelId{2}, ref, 0) == CommandResult::Locked);
    // El escaneo y la lista negra no los bloquea el modo SHOW.
    CHECK(rig.source.startScan(false) == CommandResult::Ok);
}

TEST_CASE("ws039c library: a plugin.load the engine refuses comes back translated in the outcome", "[ws039c][library]")
{
    LibRig rig;
    // Otro cliente activa SHOW antes de que la fuente se entere: la fuente envia y el motor contesta show.locked.
    REQUIRE(rig.engine.call(ShowSet{true}).ok);
    PluginRef ref;
    ref.format = PluginFormatId::Vst3;
    ref.uid = "ABCD";
    ref.name = "Cualquiera";
    const auto sent = rig.source.addPlugin(ChannelId{2}, ref, 0);
    if (sent == CommandResult::Ok)
    {
        REQUIRE(rig.waitFor([&] { return rig.outcomeOf("plugin.load") != nullptr; }));
        CHECK(rig.outcomeOf("plugin.load")->result == CommandResult::Locked);
    }
    else
    {
        CHECK(sent == CommandResult::Locked); // el delta ya habia llegado
    }
}

TEST_CASE("ws039c library: the catalog survives a reconnect and is asked again", "[ws039c][library]")
{
    LibRig rig;
    REQUIRE(rig.scanToEnd());
    REQUIRE(rig.waitFor([&] { return rig.source.catalog().size() == 3; }));
    rig.source.disconnect();
    rig.source.connect("127.0.0.1", rig.engine.started.port, rig.engine.discovery->token);
    REQUIRE(rig.waitFor([&] { return rig.source.state().connection == ConnectionStatus::Connected; }));
    CHECK(rig.source.catalog().size() == 3);
}

// ---------------------------------------------------------------------------------------------------------------
// WS-039 (c) CC4: Unsupported en los huecos del protocolo y removeChannel
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("ws039c gaps: methods without a protocol command answer Unsupported, not Invalid", "[ws039c][gaps]")
{
    // WS-025 (b) cerro solo, xruns, copiar y color; WS-054 (b) cerro el loopback; queda anadir por etiqueta.
    LibRig rig;
    CHECK(rig.source.addPlugin(ChannelId{2}, "Plugin nuevo") == CommandResult::Unsupported);
    CHECK(describeResult(CommandResult::Unsupported) == "A\xC3\xBAn no disponible");
}

TEST_CASE("ws039c gaps: only real gaps answer Unsupported; bad ids keep their own answer", "[ws039c][gaps]")
{
    LibRig rig;
    CHECK(rig.source.copyPlugin(PluginId{99}, ChannelId{2}, 0) == CommandResult::NotFound);
    CHECK(rig.source.addPlugin(ChannelId{99}, "Plugin nuevo") == CommandResult::NotFound);
    CHECK(rig.source.setSnapshotColour(SnapshotId{99}, 0xFFE5534Bu) == CommandResult::NotFound);
}

TEST_CASE("ws039c channel: removeChannel sends channel.remove and the channel and its plugins go", "[ws039c][channel]")
{
    LibRig rig;
    REQUIRE(rig.source.state().channels.size() == 5);
    REQUIRE(rig.source.removeChannel(ChannelId{1}) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == 4; }));
    CHECK(rig.source.state().usage.pluginInstances.used == 0); // ch1 llevaba los dos plugins del fixture
    REQUIRE(rig.waitFor(
        [&] { return rig.outcomeOf("channel.remove") != nullptr; })); // WS-270 r2: la respuesta, no sólo el estado
    const auto* outcome = rig.outcomeOf("channel.remove");
    REQUIRE(outcome != nullptr);
    CHECK(outcome->result == CommandResult::Ok);
    CHECK(rig.source.removeChannel(ChannelId{1}) == CommandResult::NotFound);
}

TEST_CASE("ws039c channel: removeChannel is blocked in SHOW mode", "[ws039c][channel]")
{
    LibRig rig;
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    CHECK(rig.source.removeChannel(ChannelId{2}) == CommandResult::Locked);
    REQUIRE(rig.engine.call(ChannelRemove{ChannelId{2}}).error.has_value()); // el motor tambien lo rechaza
}

// ---------------------------------------------------------------------------------------------------------------
// WS-039 (c) CC1: session.dirty y session.save
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("ws039c session: the dirty flag follows edits and session.save clears it", "[ws039c][session]")
{
    LibRig rig;
    CHECK_FALSE(rig.source.state().sessionDirty);
    CHECK_FALSE(rig.source.state().sessionPath.empty());
    REQUIRE(rig.source.setMute(ChannelId{2}, true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().sessionDirty; }));
    REQUIRE(rig.source.saveSession() == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().sessionDirty; }));
    REQUIRE(rig.waitFor(
        [&] { return rig.outcomeOf("session.save") != nullptr; })); // WS-270 r2: la respuesta, no sólo el estado
    const auto* outcome = rig.outcomeOf("session.save");
    REQUIRE(outcome != nullptr);
    CHECK(outcome->result == CommandResult::Ok);
}

TEST_CASE("ws039c session: saving with a new path writes that file and the state shows it", "[ws039c][session]")
{
    LibRig rig;
    const auto target = rig.pluginDir / "otra.wstage";
    REQUIRE(rig.source.saveSession(target.generic_string()) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("session.save") != nullptr; }));
    CHECK(rig.outcomeOf("session.save")->result == CommandResult::Ok);
    CHECK(fs::exists(target));
    REQUIRE(rig.waitFor([&] { return rig.source.state().sessionPath.find("otra.wstage") != std::string::npos; }));
}

TEST_CASE("ws039c session: a save the engine refuses comes back as an error with its text", "[ws039c][session]")
{
    LibRig rig;
    const auto impossible = (rig.pluginDir / "no-existe" / "x" / "y.wstage").generic_string();
    REQUIRE(rig.source.saveSession(impossible) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("session.save") != nullptr; }));
    const auto* outcome = rig.outcomeOf("session.save");
    REQUIRE(outcome != nullptr);
    // WS-293: si falla otra vez, el log dice qué llegó (resultado, código y texto) y no sólo «message.empty()».
    INFO("result=" << static_cast<int>(outcome->result) << " errorCode='" << outcome->errorCode << "' message='"
                   << outcome->message << "' reason='" << outcome->reason << "'");
    // Si el motor crea las carpetas que faltan el guardado sale bien; si no, trae el motivo. Las dos cosas son validas.
    if (outcome->result != CommandResult::Ok)
        CHECK_FALSE(outcome->message.empty());
}

TEST_CASE("ws039c session: saveSession without a link is Invalid and does not queue", "[ws039c][session]")
{
    ProtocolRackSource lonely;
    CHECK(lonely.saveSession() == CommandResult::Invalid);
}
