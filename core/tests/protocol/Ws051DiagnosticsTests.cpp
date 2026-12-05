// WS-051 (a): informe de diagnostico. Parte pura (buildDiagnosticsReport / renderDiagnosticsMarkdown con un estado y
// un anfitrion a mano) y parte con el motor real sin audio (procesador nulo): diagnostics.report en los dos formatos,
// anillo de avisos, diagnostics.save con ruta por defecto y explicita, rutas invalidas, modo SHOW y codec. El caso con
// audio simulado y ws-test esta en AudioEngineTests.cpp. Sin dispositivos reales. Nombres de TEST_CASE en ASCII.

#include "Ws025Support.h"
#include "engine/DiagnosticsReport.h"

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>

using namespace backlinedsp;
using namespace backlinedsp::testing;

namespace
{
std::string readFile(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

/// Estado minimo a mano: un canal con un plugin, audio abierto a 48 kHz y un aviso del escaner.
json syntheticState()
{
    return json::parse(R"({
      "engine": {"audio": {"state": "running", "backend": "ASIO", "deviceName": "Interfaz", "sampleRate": 48000.0,
                 "bufferSize": 64, "effectiveBufferSize": 64, "measuredPeriodMs": 1.333, "inputLatencySamples": 96,
                 "outputLatencySamples": 144, "cpuLoad": 0.25, "driverXruns": 3, "overruns": 1, "callbackGaps": 2,
                 "numInputs": 2, "numOutputs": 2, "lastError": null, "inputDevice": "Interfaz", "outputDevice": "Interfaz",
                 "openMs": 12.5, "device": {"backend": "ASIO", "inputNames": ["In 1", "In 2"], "outputNames": ["Out 1"],
                 "method": "openDevice"}, "render": {"nonFiniteOutputs": 0, "oversizeBlocks": 0, "recallRetries": 0,
                 "graphGeneration": 7}}, "showLocked": false, "panic": {"on": false, "since": null}},
      "session": {"id": "s-1", "name": "Bolo", "path": "C:/Bolos/bolo.wstage", "dirty": true, "readOnly": false,
                  "latencyBudgetMs": 5.0},
      "channelOrder": ["ch1", "ch2"],
      "channels": {"ch1": {"name": "Voz", "kind": "input", "shape": "linear", "active": true, "chain": ["pl1"],
                           "latencySamples": 480, "compensationSamples": 0},
                   "ch2": {"name": "Guitarra", "kind": "input", "shape": "linear", "active": true, "chain": [],
                           "latencySamples": 480, "compensationSamples": 480}},
      "plugins": {"pl1": {"label": "Compresor", "bypass": false, "missing": false, "active": true, "latencySamples": 480,
                          "instance": "ready", "ref": {"format": "VST3", "uid": "u", "name": "Comp", "vendor": "ACME",
                          "version": "1.2.3"}}},
      "latency": {"generation": 7, "maxOutputSamples": 480, "nodes": {}, "delays": [{"from": "ch2.in", "to": "ch2.out",
                  "samples": 480}]},
      "snapshotOrder": ["sn1"],
      "scanner": {"running": false, "lastSummary": {"found": 10, "fromCache": 8, "cancelled": false,
                  "failures": [{"file": "C:/Plugins/malo.vst3", "reason": "crashed"}]}},
      "clients": [{"clientId": 1, "kind": "desktopUi", "name": "BacklineDSP"}],
      "network": {"lan": true, "port": 9470, "addresses": ["192.168.1.20"]},
      "control": {"map": {"midiDevice": "Mi Controlador", "bindingOrder": ["bd1", "bd2"], "bindings": {}},
                  "midiOpen": true, "oscOpen": false, "oscPort": null, "dropped": 0, "lastError": null,
                  "lastMessage": {"kind": "programChange", "channel": 1, "number": 5, "value": 0, "ageMs": 100}}
    })");
}

DiagnosticsHost syntheticHost()
{
    DiagnosticsHost host;
    host.product = "BacklineDSP";
    host.appVersion = "1.2.3";
    host.protocolVersion = "1.0";
    host.generatedAt = "2026-10-29T12:00:00Z";
    host.os = "Windows 11";
    host.cpu = "CPU de prueba";
    host.cpuCores = 8;
    host.memoryMb = 16384;
    host.hostName = "EQUIPO-TECNICO";
    host.dataDirectory = "C:/Datos/BacklineDSP";
    host.engineUptimeMs = 125000;
    host.sessionBytes = 4096;
    host.blacklist =
        json::array({{{"path", "C:/Plugins/malo.vst3"}, {"reason", "crashed"}, {"when", "2026-10-28T10:00:00Z"}}});
    host.notices.push_back({1500, "notice", "warning", "plugin.latencyDiffers", "Linea 1\nlinea 2 con | barra"});
    host.notices.push_back({2500, "command", "error", "show.locked", "routing.connect: bloqueado"});
    return host;
}

json reportOf(TestEngine& e, const std::string& format = "json", bool includeNotices = true)
{
    const auto result = e.call(DiagnosticsReport{format, includeNotices});
    REQUIRE(result.ok);
    const auto data = json::parse(result.data);
    CHECK(data.at("format") == format);
    return data;
}

std::vector<std::string> noticeCodes(const json& report)
{
    std::vector<std::string> codes;
    for (const auto& n : report.at("notices"))
        codes.push_back(n.at("code").get<std::string>());
    return codes;
}
} // namespace

TEST_CASE("ws051 report: the structured report carries every section with the right numbers", "[ws051]")
{
    const auto report = buildDiagnosticsReport(syntheticState(), syntheticHost(), true);
    CHECK(report.at("schemaVersion") == 1);
    CHECK(report.at("generator") == "BacklineDSP 1.2.3");
    CHECK(report.at("app").at("protocolVersion") == "1.0");
    CHECK(report.at("system").at("hostName") == "EQUIPO-TECNICO");
    CHECK(report.at("system").at("cores") == 8);

    const auto& audio = report.at("audio");
    CHECK(audio.at("backend") == "ASIO");
    CHECK(audio.at("openMs") == 12.5);
    CHECK(audio.at("deviceLatencyMs") == 5.0); // (96 + 144) muestras a 48 kHz
    CHECK(audio.at("device").at("inputs") == 2);
    CHECK(report.at("performance").at("driverXruns") == 3);
    CHECK(report.at("performance").at("cpuLoad") == 0.25);

    const auto& latency = report.at("latency");
    CHECK(latency.at("maxOutputSamples") == 480);
    CHECK(latency.at("maxOutputMs") == 10.0);
    CHECK(latency.at("budgetMs") == 5.0);
    REQUIRE(latency.at("channels").size() == 2);
    CHECK(latency.at("channels")[1].at("compensationSamples") == 480);
    CHECK(latency.at("delays").size() == 1);

    REQUIRE(report.at("plugins").size() == 1);
    const auto& plugin = report.at("plugins")[0];
    CHECK(plugin.at("channel") == "ch1");
    CHECK(plugin.at("name") == "Comp");
    CHECK(plugin.at("version") == "1.2.3");
    CHECK(plugin.at("latencySamples") == 480);
    CHECK(plugin.at("latencyMs") == 10.0);
    CHECK(plugin.at("instance") == "ready");

    CHECK(report.at("scanner").at("lastSummary").at("failures").size() == 1);
    CHECK(report.at("scanner").at("blacklist").size() == 1);
    CHECK(report.at("notices").size() == 2);
    CHECK(report.at("control").at("midiDevice") == "Mi Controlador");
    CHECK(report.at("control").at("bindings") == 2);
    CHECK(report.at("network").at("clients").size() == 1);
    CHECK(report.at("session").at("path") == "C:/Bolos/bolo.wstage");
    CHECK(report.at("session").at("sizeBytes") == 4096);
    CHECK(report.at("session").at("plugins") == 1);
}

TEST_CASE("ws051 report: the Markdown has the sections in order, a header and a closing line", "[ws051]")
{
    const auto text = renderDiagnosticsMarkdown(buildDiagnosticsReport(syntheticState(), syntheticHost(), true));
    CHECK(text.rfind("# Informe de diagn", 0) == 0);
    CHECK(text.find("Versi\xC3\xB3n 1.2.3") != std::string::npos);
    CHECK(text.find("2026-10-29T12:00:00Z") != std::string::npos);

    std::size_t position = 0;
    for (const char* heading :
         {"## 1. ", "## 2. Sistema", "## 3. Dispositivo de audio", "## 4. Rendimiento", "## 5. Latencia",
          "## 6. Plugins", "## 7. Esc", "## 8. Avisos", "## 9. Control", "## 10. Red", "## 11. Sesi"})
    {
        const auto at = text.find(heading, position);
        INFO(heading);
        REQUIRE(at != std::string::npos);
        position = at;
    }
    CHECK(text.find("| Latencia del dispositivo (entrada + salida) | 5 ms |") != std::string::npos);
    CHECK(text.find("| Carga de CPU | 25 % |") != std::string::npos);
    CHECK(text.find("| Xruns del driver | 3 |") != std::string::npos);
    CHECK(text.find("EQUIPO-TECNICO") != std::string::npos);
    CHECK(text.find("C:/Plugins/malo.vst3") != std::string::npos);
    CHECK(text.find("Mi Controlador") != std::string::npos);
    CHECK(text.find("C:/Bolos/bolo.wstage") != std::string::npos);
    const std::string closing = "Generado por BacklineDSP 1.2.3\n";
    REQUIRE(text.size() > closing.size());
    CHECK(text.compare(text.size() - closing.size(), closing.size(), closing) == 0);
}

TEST_CASE("ws051 report: notices can be left out and table cells stay on one line", "[ws051]")
{
    const auto without = buildDiagnosticsReport(syntheticState(), syntheticHost(), false);
    CHECK(without.at("notices").is_null());
    CHECK(renderDiagnosticsMarkdown(without).find("omitidos a petici") != std::string::npos);

    const auto text = renderDiagnosticsMarkdown(buildDiagnosticsReport(syntheticState(), syntheticHost(), true));
    CHECK(text.find("Linea 1 linea 2 con \\| barra") != std::string::npos); // salto de linea y barra escapados
}

TEST_CASE("ws051 report: an empty state still produces a report", "[ws051]")
{
    const auto report = buildDiagnosticsReport(json::object(), DiagnosticsHost{}, true);
    CHECK(report.at("schemaVersion") == 1);
    CHECK(report.at("plugins").empty());
    CHECK(report.at("session").at("sizeBytes").is_null());
    CHECK_FALSE(renderDiagnosticsMarkdown(report).empty());
}

TEST_CASE("ws051 engine: diagnostics.report answers in Markdown and in JSON", "[ws051][engine]")
{
    TestEngine e(routingSession());
    const auto markdown = reportOf(e, "markdown");
    const auto text = markdown.at("text").get<std::string>();
    CHECK(text.find("# Informe de diagn") != std::string::npos);
    CHECK(text.find("BacklineDSP Test") != std::string::npos);
    CHECK(text.find("| Versi\xC3\xB3n | 0.0.1 |") != std::string::npos);
    CHECK(text.find("Generado por BacklineDSP 0.0.1") != std::string::npos);
    CHECK(text.find("## 6. Plugins cargados") != std::string::npos);

    const auto report = json::parse(reportOf(e, "json").at("text").get<std::string>());
    CHECK(report.at("schemaVersion") == 1);
    CHECK(report.at("app").at("product") == "BacklineDSP Test");
    CHECK(report.at("app").at("protocolVersion") == "1.0");
    CHECK(report.at("system").at("os").is_string());
    CHECK(report.at("system").at("hostName").is_string());
    CHECK(report.at("audio").at("state") == "closed"); // procesador nulo: sin audio
    CHECK(report.at("plugins").size() == 2);           // pl1 y pl2 del fixture
    CHECK(report.at("plugins")[0].at("id") == "pl1");
    CHECK(report.at("plugins")[0].at("channel") == "ch1");
    CHECK(report.at("latency").at("channels").size() == 5);
    CHECK(report.at("session").at("name").is_string());
    CHECK(report.at("session").at("sizeBytes").is_number()); // el motor abrio un archivo de sesion
    CHECK(report.at("session").at("sizeBytes").get<std::uint64_t>() > 0);
    CHECK(report.at("network").at("clients").size() == 1);
    CHECK(report.at("scanner").at("blacklist").is_array());
}

TEST_CASE("ws051 engine: the notice ring keeps the last 50 and records rejected commands", "[ws051][engine]")
{
    TestEngine e(routingSession());
    for (int i = 0; i < 3; ++i) // tres fallos: canal inexistente
        CHECK_FALSE(e.call(ChannelRemove{ChannelId{99}}).ok);
    auto first = json::parse(reportOf(e).at("text").get<std::string>());
    REQUIRE(first.at("notices").size() == 3);
    CHECK(first.at("notices")[0].at("source") == "command");
    CHECK(first.at("notices")[0].at("level") == "error");
    CHECK(first.at("notices")[0].at("code") == "notFound.channel");
    CHECK(first.at("notices")[0].at("message").get<std::string>().rfind("channel.remove: ", 0) == 0);

    for (int i = 0; i < 30; ++i) // 60 avisos panic.on / panic.off
    {
        REQUIRE(e.call(PanicSet{true}).ok);
        REQUIRE(e.call(PanicSet{false}).ok);
    }
    const auto report = json::parse(reportOf(e).at("text").get<std::string>());
    const auto codes = noticeCodes(report);
    REQUIRE(codes.size() == 50);
    CHECK(codes.front() == "panic.on"); // los tres fallos y los 10 primeros avisos ya cayeron
    CHECK(codes.back() == "panic.off");
    for (const auto& n : report.at("notices"))
        CHECK(n.at("source") == "notice");
    CHECK(report.at("notices")[0].at("atMs").get<std::uint64_t>() <=
          report.at("notices")[49].at("atMs").get<std::uint64_t>());

    const auto quiet = json::parse(reportOf(e, "json", false).at("text").get<std::string>());
    CHECK(quiet.at("notices").is_null());
}

TEST_CASE("ws051 engine: diagnostics.save writes to the data folder by default", "[ws051][engine][save]")
{
    TestEngine e(routingSession());
    const auto result = e.call(DiagnosticsSave{});
    REQUIRE(result.ok);
    const auto data = json::parse(result.data);
    const auto savedPath = data.at("path").get<std::string>();
    const std::filesystem::path file(std::u8string(savedPath.begin(), savedPath.end()));
    CHECK(file.parent_path() == e.dataDir.path / "diagnostics");
    CHECK(file.filename().string().rfind("backlinedsp-", 0) == 0);
    CHECK(file.extension() == ".md");
    REQUIRE(std::filesystem::exists(file));
    const auto text = readFile(file);
    CHECK(text.find("# Informe de diagn") == 0);
    CHECK(data.at("bytes") == text.size());
    CHECK(data.at("format") == "markdown");
    CHECK_FALSE(std::filesystem::exists(file.string() + ".tmp")); // escritura atomica: sin temporal

    DiagnosticsSave asJson;
    asJson.format = "json";
    const auto second = json::parse(e.call(asJson).data);
    const std::filesystem::path jsonFile(second.at("path").get<std::string>());
    CHECK(jsonFile.extension() == ".json");
    CHECK(json::parse(readFile(jsonFile)).at("schemaVersion") == 1);
    CHECK(jsonFile != file);
}

TEST_CASE("ws051 engine: diagnostics.save accepts an absolute path and replaces the file", "[ws051][engine][save]")
{
    TestEngine e(routingSession());
    const auto target = e.dataDir.path / "mis informes" / "informe.md";
    std::filesystem::create_directories(target.parent_path());
    {
        std::ofstream(target) << "viejo";
    }
    DiagnosticsSave save;
    save.path = target.generic_string();
    const auto result = e.call(save);
    REQUIRE(result.ok);
    CHECK(json::parse(result.data).at("path") == target.generic_string());
    CHECK(readFile(target).find("# Informe de diagn") == 0);

    save.path = (e.dataDir.path / "nueva carpeta" / "informe.json").generic_string(); // crea la carpeta que falte
    save.format = "json";
    save.includeNotices = false;
    REQUIRE(e.call(save).ok);
    const auto report = json::parse(readFile(*save.path));
    CHECK(report.at("notices").is_null());
}

TEST_CASE("ws051 engine: diagnostics.save rejects relative paths and folders", "[ws051][engine][save]")
{
    TestEngine e(routingSession());
    DiagnosticsSave relative;
    relative.path = "informes/informe.md";
    CHECK(errorCodeOf(e.call(relative)) == "protocol.badMessage");
    relative.path = "";
    CHECK(errorCodeOf(e.call(relative)) == "protocol.badMessage");
    DiagnosticsSave folder;
    folder.path = e.dataDir.path.generic_string();
    CHECK(errorCodeOf(e.call(folder)) == "protocol.badMessage");
    CHECK_FALSE(std::filesystem::exists(e.dataDir.path / "diagnostics")); // nada se escribio por el camino
    CHECK_FALSE(std::filesystem::exists(std::filesystem::path("informes")));

    // Los rechazos de los propios comandos de diagnostico no llenan el anillo.
    const auto report = json::parse(reportOf(e).at("text").get<std::string>());
    CHECK(report.at("notices").empty());
}

TEST_CASE("ws051 engine: diagnostics.* work in SHOW and do not touch the session", "[ws051][engine][show]")
{
    TestEngine e(routingSession());
    REQUIRE(e.call(ShowSet{true}).ok);
    const auto before = e.state();
    CHECK(reportOf(e, "markdown").at("text").get<std::string>().find("| Modo SHOW | s") != std::string::npos);
    DiagnosticsSave save;
    save.path = (e.dataDir.path / "show.md").generic_string();
    const auto saved = e.call(save);
    CHECK(saved.ok);
    CHECK(errorCodeOf(saved).empty());
    const auto after = e.state();
    CHECK(after.at("session").at("dirty") == before.at("session").at("dirty"));
    CHECK(after.at("session").at("dirty") == false);
}

TEST_CASE("ws051 codec: diagnostics commands round-trip and a bad format is rejected", "[ws051][codec]")
{
    DiagnosticsSave save;
    save.path = "C:/Informes/diag.json";
    save.format = "json";
    save.includeNotices = false;
    for (const Command& command : {Command{DiagnosticsReport{"json", false}}, Command{DiagnosticsReport{}},
                                   Command{save}, Command{DiagnosticsSave{}}})
    {
        const auto text = serialize(ClientMessage{CommandEnvelope{7, command}});
        ErrorInfo error;
        const auto parsed = parseClientMessage(text, error);
        INFO(text);
        REQUIRE(parsed.has_value());
        CHECK(serialize(*parsed) == text);
    }

    ErrorInfo error;
    CHECK(parseClientMessage(R"({"type":"diagnostics.report","id":1,"data":{}})", error).has_value());
    const auto defaults = parseClientMessage(R"({"type":"diagnostics.save","id":2,"data":{}})", error);
    REQUIRE(defaults.has_value());
    const auto& parsedSave = std::get<DiagnosticsSave>(std::get<CommandEnvelope>(*defaults).command);
    CHECK_FALSE(parsedSave.path.has_value());
    CHECK(parsedSave.format == "markdown");
    CHECK(parsedSave.includeNotices);

    ErrorInfo bad;
    CHECK_FALSE(parseClientMessage(R"({"type":"diagnostics.report","id":3,"data":{"format":"pdf"}})", bad).has_value());
    CHECK(bad.code == ErrorCode::ProtocolBadMessage);
    CHECK_FALSE(parseClientMessage(R"({"type":"diagnostics.save","id":4,"data":{"format":1}})", bad).has_value());
    CHECK_FALSE(
        parseClientMessage(R"({"type":"diagnostics.report","id":5,"data":{"includeNotices":"si"}})", bad).has_value());
}
