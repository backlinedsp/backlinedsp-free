// backlinedsp-cli: cliente de línea de comandos del protocolo (WS-017, ADR-0003).
//
//   backlinedsp-cli health
//   backlinedsp-cli state
//   backlinedsp-cli set-param <nodeId> <paramId> <valor 0..1>
//   backlinedsp-cli shutdown [--no-save]
//   backlinedsp-cli scan [--rescan] [--wait] [--timeout=<s>]   scanner.start; con --wait imprime el progreso (WS-013)
//   backlinedsp-cli plugins                                      plugins.catalog: el catalogo de plugins en JSON
//   backlinedsp-cli export-rfx <canal> <archivo.RfxChain> [--state]  chain.exportRfx (WS-038)
//   backlinedsp-cli import-rfx <canal> <archivo.RfxChain>            chain.importRfx (WS-038)
//
// WS-025: routing, show, control y lista negra (los comandos van por el codec del protocolo, así que validan igual):
//   backlinedsp-cli cmd <type> [<json data>]                     cualquier comando: cmd routing.toLinear
//   '{"channelId":"ch1"}' backlinedsp-cli add-bus <nombre> [--width=1|2]               channel.addBus backlinedsp-cli
//   send-add <canal> <chN|plN> [--pre]           send.add a un bus (chN) o a la key de un plugin (plN) backlinedsp-cli
//   connect <canal> <desde> <hasta> [--sidechain]    routing.connect (extremos: in, pre, chN.in, plN, ndN)
//   backlinedsp-cli disconnect <canal> <desde> <hasta> [--sidechain]  routing.disconnect
//   backlinedsp-cli to-linear <canal>                            routing.toLinear
//   backlinedsp-cli shapes                                       forma (`shape`) y routing de cada canal
//   backlinedsp-cli show <on|off>                                show.set
//   backlinedsp-cli learn <mute chN|bypass plN|recall snN|step +1|step -1|panic|cancel> [etiqueta]   control.learn.*
//   backlinedsp-cli bindings                                     el mapa de control del estado
//   backlinedsp-cli devices | set-device <id|nombre>             control.devices / control.setDevice
//   backlinedsp-cli blacklist | unblacklist <ruta>               scanner.blacklist / scanner.unblacklist
//
// WS-025 (b):
//   backlinedsp-cli solo <canal> <on|off>                        channel.solo
//   backlinedsp-cli reset-xruns                                  audio.resetXruns
//   backlinedsp-cli snapshot-colour <snN> <#RRGGBB|none>         snapshot.setColour
//   backlinedsp-cli snapshot-key <snN> [tecla]                   snapshot.setKeyTrigger (sin tecla = quitarla)
//   backlinedsp-cli plugin-copy <plN> <canal> [slot]             plugin.copy
//
// WS-050 (a):
//   backlinedsp-cli panic <on|off>                               panic.set (botón de pánico; vale en modo SHOW)
//   backlinedsp-cli learn panic [etiqueta]                       control.learn.start con la acción de pánico
//
// WS-051 (a):
//   backlinedsp-cli diagnostics [--json] [--no-notices]          diagnostics.report: imprime el informe (Markdown o
//   JSON) backlinedsp-cli diagnostics [--json] --save | <ruta>         diagnostics.save: lo guarda (carpeta de datos o
//   ruta)
//
// WS-252 (b): bus de escucha (por dónde suenan los solos)
//   backlinedsp-cli listen [status]                              estado de la escucha y de los solos (`listen`, `solo`)
//   backlinedsp-cli listen set [<salida>[,<salida>]] [--point=pfl|afl] [--gain=<dB>]   listen.set (sin salidas sólo
//                                                              ajusta el punto o el nivel de la escucha ya designada)
//   backlinedsp-cli listen clear                                 listen.clear
//
// WS-054:
//   backlinedsp-cli loopback [<salida> <entrada>] [--level=<dBFS>]  audio.loopback.start y espera el resultado en
//                                                              engine.audio.loopback (sale 0 con done, 1 si no)
//   backlinedsp-cli loopback cancel                              audio.loopback.cancel
//
// Opciones comunes: --port=<n> y --token=<t> (por defecto, los de engine.json). Salida: JSON en stdout. Códigos de
// salida: 0 correcto, 1 el motor rechazó la orden, 2 uso incorrecto o motor inalcanzable.

#include "backlinedsp/protocol/ProtocolServer.h"
#include "backlinedsp/session/StripBridge.h"
#include "protocol/EngineClient.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <variant>
#include <vector>

using namespace backlinedsp;
using json = nlohmann::json;

namespace
{
struct Args
{
    std::string command;
    std::vector<std::string> positional;
    std::optional<std::uint16_t> port;
    std::string token;
    bool noSave = false;
    bool rescan = false;
    bool wait = false;
    bool pre = false;                 // WS-025
    bool sidechain = false;           // WS-025
    int width = 2;                    // WS-025
    bool includeState = false;        // WS-038
    bool asJson = false;              // WS-051
    bool save = false;                // WS-051
    bool noNotices = false;           // WS-051
    std::optional<double> levelDb;    // WS-054
    std::optional<std::string> point; // WS-252 (b): --point=pfl|afl
    std::optional<double> gainDb;     // WS-252 (b): --gain=<dB>
    int timeoutSeconds = 600;
};

Args parseArgs(int argc, char** argv)
{
    Args args;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg.rfind("--port=", 0) == 0)
            args.port = static_cast<std::uint16_t>(std::atoi(arg.c_str() + 7));
        else if (arg.rfind("--token=", 0) == 0)
            args.token = arg.substr(8);
        else if (arg == "--no-save")
            args.noSave = true;
        else if (arg == "--rescan")
            args.rescan = true;
        else if (arg == "--wait")
            args.wait = true;
        else if (arg == "--pre") // WS-025
            args.pre = true;
        else if (arg == "--sidechain") // WS-025
            args.sidechain = true;
        else if (arg.rfind("--width=", 0) == 0) // WS-025
            args.width = std::atoi(arg.c_str() + 8);
        else if (arg == "--state") // WS-038
            args.includeState = true;
        else if (arg == "--json") // WS-051
            args.asJson = true;
        else if (arg == "--save") // WS-051
            args.save = true;
        else if (arg == "--no-notices") // WS-051
            args.noNotices = true;
        else if (arg.rfind("--point=", 0) == 0) // WS-252 (b)
            args.point = arg.substr(8);
        else if (arg.rfind("--gain=", 0) == 0) // WS-252 (b)
            args.gainDb = std::atof(arg.c_str() + 7);
        else if (arg.rfind("--level=", 0) == 0) // WS-054
            args.levelDb = std::atof(arg.c_str() + 8);
        else if (arg.rfind("--timeout=", 0) == 0)
            args.timeoutSeconds = std::atoi(arg.c_str() + 10);
        else if (args.command.empty())
            args.command = arg;
        else
            args.positional.push_back(arg);
    }
    return args;
}

int usage()
{
    std::cerr
        << "Uso: backlinedsp-cli <health|state|set-param|shutdown|scan|plugins> [argumentos] [--port=N] [--token=T]\n"
           "  health                              GET /api/health\n"
           "  state                               imprime el documento de estado\n"
           "  set-param <nodeId> <paramId> <v>    param.set (v entre 0 y 1) y muestra delta + result\n"
           "  shutdown [--no-save]                engine.shutdown\n"
           "  scan [--rescan] [--wait]            scanner.start; --wait imprime el progreso hasta que termina\n"
           "  plugins                             plugins.catalog\n"
           "  cmd <type> [<json data>]            cualquier comando del protocolo (WS-025)\n"
           "  add-bus | send-add | connect | disconnect | to-linear | shapes | show | learn | bindings | devices |\n"
           "  set-device | blacklist | unblacklist   routing, control y lista negra (ver la cabecera de main.cpp)\n"
           "  solo | reset-xruns | snapshot-colour | snapshot-key | plugin-copy   WS-025 (b), ver la cabecera\n"
           "  panic <on|off>                      panic.set: botón de pánico (WS-050)\n"
           "  listen [status] | listen set [<salidas>] [--point=pfl|afl] [--gain=<dB>] | listen clear   escucha "
           "(WS-252)\n"
           "  diagnostics [--json] [--save|<ruta>] informe de diagnóstico: imprime o guarda (WS-051)\n"
           "  loopback [<salida> <entrada>] [--level=<dBFS>] | loopback cancel   medida de latencia real (WS-054)\n"
           "  export-rfx <ch1> <archivo> [--state] chain.exportRfx: cadena del canal a .RfxChain de Reaper\n"
           "  import-rfx <ch1> <archivo>          chain.importRfx: añade los plugins de un .RfxChain al canal\n";
    return 2;
}

/// Puerto y token: los de la línea de comandos o los de engine.json.
bool resolveTarget(const Args& args, std::uint16_t& port, std::string& token)
{
    const auto discovery = readDiscoveryFile();
    port = args.port ? *args.port : (discovery ? discovery->port : 0);
    token = !args.token.empty() ? args.token : (discovery ? discovery->token : std::string{});
    if (port == 0)
    {
        std::cerr << "No hay motor: no existe engine.json y no se indicó --port\n";
        return false;
    }
    return true;
}

int runHealth(std::uint16_t port)
{
    const auto reply = httpGet("127.0.0.1", port, "/api/health");
    if (reply.status != 200)
    {
        std::cerr << "health: sin respuesta del motor en el puerto " << port << " (status " << reply.status << ")\n";
        return 2;
    }
    std::cout << reply.body << "\n";
    const auto body = json::parse(reply.body, nullptr, false);
    return body.is_object() && body.value("ok", false) ? 0 : 1;
}

bool connect(EngineClient& client, std::uint16_t port, const std::string& token)
{
    EngineClient::Options options;
    options.port = port;
    options.token = token;
    if (client.connect(options))
        return true;
    if (client.lastError())
        std::cerr << "El motor rechazó la conexión: " << client.lastError()->message << " ("
                  << toString(client.lastError()->code) << ")\n";
    else
        std::cerr << "No se pudo conectar con el motor en el puerto " << port << "\n";
    return false;
}

int runState(std::uint16_t port, const std::string& token)
{
    EngineClient client;
    if (!connect(client, port, token))
        return 2;
    const auto state = json::parse(client.lastStateFull()->state, nullptr, false);
    std::cout << state.dump(2) << "\n";
    return 0;
}

int runCommand(std::uint16_t port, const std::string& token, const Command& command)
{
    EngineClient client;
    if (!connect(client, port, token))
        return 2;
    const auto id = client.sendCommand(command);
    std::vector<ServerMessage> seen;
    // WS-022: audio.describeDevice y audio.listDevices con detalle responden al terminar las sondas de dispositivo.
    const bool audioQuery =
        std::holds_alternative<AudioDescribeDevice>(command) || std::holds_alternative<AudioListDevices>(command);
    const auto result =
        audioQuery ? client.waitForResult(id, &seen, std::chrono::seconds(120)) : client.waitForResult(id, &seen);
    for (const auto& message : seen)
        if (std::holds_alternative<Delta>(message) || std::holds_alternative<Notice>(message))
            std::cout << serialize(message) << "\n";
    if (!result)
    {
        std::cerr << "El motor no confirmó el comando\n";
        return 2;
    }
    std::cout << serialize(ServerMessage{*result}) << "\n";
    return result->ok ? 0 : 1;
}

/// ¿Este delta deja el escáner parado? (el motor puede publicar `/scanner/running` o el objeto `/scanner` entero)
bool scannerStopped(const Delta& delta)
{
    for (const auto& op : delta.ops)
    {
        if (op.op == DeltaOpKind::Remove)
            continue;
        const auto value = json::parse(op.value, nullptr, false);
        if (op.path == "/scanner/running" && value == json(false))
            return true;
        if (op.path == "/scanner" && value.is_object() && value.value("running", true) == false)
            return true;
    }
    return false;
}

bool touchesScanner(const Delta& delta)
{
    for (const auto& op : delta.ops)
        if (op.path.rfind("/scanner", 0) == 0)
            return true;
    return false;
}

/// `scan`: scanner.start y, con --wait, los deltas de `scanner` hasta que `running` vuelve a false.
int runScan(std::uint16_t port, const std::string& token, const Args& args)
{
    EngineClient client;
    if (!connect(client, port, token))
        return 2;
    ScannerStart start;
    start.rescanAll = args.rescan;
    const auto id = client.sendCommand(start);
    std::vector<ServerMessage> seen;
    const auto result = client.waitForResult(id, &seen);
    if (!result)
    {
        std::cerr << "El motor no confirmó scanner.start\n";
        return 2;
    }
    for (const auto& message : seen)
        if (const auto* delta = std::get_if<Delta>(&message); delta && touchesScanner(*delta))
            std::cout << serialize(message) << "\n";
    std::cout << serialize(ServerMessage{*result}) << "\n";
    if (!result->ok || !args.wait)
        return result->ok ? 0 : 1;

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(args.timeoutSeconds);
    while (std::chrono::steady_clock::now() < deadline)
    {
        const auto message = client.receive(std::chrono::seconds(1));
        if (!message)
            continue;
        const auto* delta = std::get_if<Delta>(&*message);
        if (!delta || !touchesScanner(*delta))
            continue;
        std::cout << serialize(*message) << "\n";
        if (scannerStopped(*delta))
            return 0;
    }
    std::cerr << "scan: el escaneo no terminó en " << args.timeoutSeconds << " s\n";
    return 2;
}

/// `plugins`: plugins.catalog; imprime el cuerpo de la respuesta.
int runPlugins(std::uint16_t port, const std::string& token)
{
    EngineClient client;
    if (!connect(client, port, token))
        return 2;
    const auto id = client.sendCommand(PluginsCatalog{});
    const auto result = client.waitForResult(id);
    if (!result)
    {
        std::cerr << "El motor no confirmó plugins.catalog\n";
        return 2;
    }
    std::cout << result->data << "\n";
    return result->ok ? 0 : 1;
}

/// `diagnostics`: sin destino imprime el informe tal cual (Markdown, o JSON con --json); con `--save` o una ruta lo
/// guarda y muestra el `result` (la ruta escrita). Una ruta relativa se hace absoluta con la carpeta actual.
int runDiagnostics(std::uint16_t port, const std::string& token, const Args& args)
{
    const std::string format = args.asJson ? "json" : "markdown";
    if (args.positional.size() > 1)
    {
        std::cerr << "Uso: diagnostics [--json] [--no-notices] [--save | <ruta>]\n";
        return 2;
    }
    if (args.save || !args.positional.empty())
    {
        DiagnosticsSave save;
        save.format = format;
        save.includeNotices = !args.noNotices;
        if (!args.positional.empty())
        {
            const auto absolute = std::filesystem::absolute(std::filesystem::path(args.positional[0]));
            const auto utf8 = absolute.generic_u8string();
            save.path = std::string(utf8.begin(), utf8.end());
        }
        return runCommand(port, token, save);
    }
    EngineClient client;
    if (!connect(client, port, token))
        return 2;
    const auto id = client.sendCommand(DiagnosticsReport{format, !args.noNotices});
    const auto result = client.waitForResult(id);
    if (!result)
    {
        std::cerr << "El motor no confirmó diagnostics.report\n";
        return 2;
    }
    if (!result->ok)
    {
        std::cout << serialize(ServerMessage{*result}) << "\n";
        return 1;
    }
    const auto data = json::parse(result->data, nullptr, false);
    std::cout << (data.is_object() ? data.value("text", std::string{}) : std::string{});
    return 0;
}

// --- WS-054: medida de loopback ---

/// Aplica un delta (rutas JSON Pointer) a la copia local del documento de estado.
void applyDelta(json& state, const Delta& delta)
{
    for (const auto& op : delta.ops)
    {
        try
        {
            const json::json_pointer pointer(op.path);
            if (op.op != DeltaOpKind::Remove)
            {
                state[pointer] = json::parse(op.value, nullptr, false);
                continue;
            }
            if (!state.contains(pointer))
                continue;
            auto& parent = state.at(pointer.parent_pointer());
            if (parent.is_object())
                parent.erase(pointer.back());
            else if (parent.is_array())
                parent.erase(static_cast<std::size_t>(std::stoul(pointer.back())));
        }
        catch (const std::exception&)
        {
            // ruta que no encaja con la copia local: se ignora (la CLI sólo lee engine.audio.loopback)
        }
    }
}

bool touchesLoopback(const Delta& delta)
{
    for (const auto& op : delta.ops)
        if (op.path.rfind("/engine/audio/loopback", 0) == 0 || op.path == "/engine/audio" || op.path == "/engine")
            return true;
    return false;
}

/// `loopback`: audio.loopback.start y los deltas de `engine.audio.loopback` hasta que deja `measuring`; imprime el
/// resultado final. `loopback cancel`: audio.loopback.cancel.
int runLoopback(std::uint16_t port, const std::string& token, const Args& args)
{
    const auto& a = args.positional;
    if (a.size() == 1 && a[0] == "cancel")
        return runCommand(port, token, AudioLoopbackCancel{});
    if (a.size() != 0 && a.size() != 2)
    {
        std::cerr << "Uso: backlinedsp-cli loopback [<salida> <entrada>] [--level=<dBFS>] | loopback cancel\n";
        return 2;
    }
    AudioLoopbackStart start;
    if (a.size() == 2)
    {
        start.output = std::atoi(a[0].c_str());
        start.input = std::atoi(a[1].c_str());
    }
    if (args.levelDb)
        start.levelDb = static_cast<float>(*args.levelDb);

    EngineClient client;
    if (!connect(client, port, token))
        return 2;
    auto state = json::parse(client.lastStateFull()->state, nullptr, false);
    const auto id = client.sendCommand(start);
    std::vector<ServerMessage> seen;
    const auto result = client.waitForResult(id, &seen);
    if (!result)
    {
        std::cerr << "El motor no confirmó audio.loopback.start\n";
        return 2;
    }
    const auto phase = [&]
    {
        const json::json_pointer pointer("/engine/audio/loopback/phase");
        return state.contains(pointer) && state.at(pointer).is_string() ? state.at(pointer).get<std::string>()
                                                                        : std::string("idle");
    };
    const auto handle = [&](const ServerMessage& message)
    {
        if (const auto* delta = std::get_if<Delta>(&message))
        {
            applyDelta(state, *delta);
            if (touchesLoopback(*delta))
                std::cout << serialize(message) << "\n";
        }
        else if (const auto* notice = std::get_if<Notice>(&message); notice && notice->code == "audio.loopback")
            std::cout << serialize(message) << "\n";
    };
    for (const auto& message : seen)
        handle(message);
    std::cout << serialize(ServerMessage{*result}) << "\n";
    if (!result->ok)
        return 1;

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(std::min(args.timeoutSeconds, 30));
    while (phase() == "measuring" && std::chrono::steady_clock::now() < deadline)
        if (const auto message = client.receive(std::chrono::milliseconds(250)))
            handle(*message);
    const json::json_pointer pointer("/engine/audio/loopback");
    const auto loopback = state.contains(pointer) ? state.at(pointer) : json(nullptr);
    std::cout << json{{"loopback", loopback}}.dump(2) << "\n";
    if (phase() == "measuring")
    {
        std::cerr << "loopback: la medida no terminó a tiempo\n";
        return 2;
    }
    return phase() == "done" ? 0 : 1;
}

// --- fin WS-054 ---

// --- WS-025: routing, show, control y lista negra ---

/// Estado actual del motor (el `state.full` del handshake). nullopt si no conecta.
std::optional<json> fetchState(std::uint16_t port, const std::string& token)
{
    EngineClient client;
    if (!connect(client, port, token))
        return std::nullopt;
    return json::parse(client.lastStateFull()->state, nullptr, false);
}

int runShapes(std::uint16_t port, const std::string& token)
{
    const auto state = fetchState(port, token);
    if (!state)
        return 2;
    json out = json::object();
    for (const auto& id : state->at("channelOrder"))
    {
        const auto& channel = state->at("channels").at(id.get<std::string>());
        json entry = {{"kind", channel.at("kind")},   {"shape", channel.at("shape")},
                      {"chain", channel.at("chain")}, {"routing", channel.at("routing")},
                      {"nodes", channel.at("nodes")}, {"sends", channel.at("sends")}};
        out[id.get<std::string>()] = std::move(entry);
    }
    std::cout << out.dump(2) << "\n";
    return 0;
}

/// `listen [status]`: la escucha y los solos del estado (WS-252 b).
int runListenStatus(std::uint16_t port, const std::string& token)
{
    const auto state = fetchState(port, token);
    if (!state)
        return 2;
    if (!state->contains("listen") || !state->contains("solo"))
    {
        std::cerr << "listen: este motor no publica la escucha (es anterior a WS-252)\n";
        return 2;
    }
    std::cout << json{{"listen", state->at("listen")}, {"solo", state->at("solo")}}.dump(2) << "\n";
    return 0;
}

int runBindings(std::uint16_t port, const std::string& token)
{
    const auto state = fetchState(port, token);
    if (!state)
        return 2;
    const auto& control = state->at("control");
    std::cout << json{{"learn", control.at("learn")},
                      {"map", control.at("map")},
                      {"lastError", control.at("lastError")}}
                     .dump(2)
              << "\n";
    return 0;
}

/// `cmd <type> [json]`: construye el mensaje y lo pasa por el codec, que valida igual que el motor.
std::optional<Command> commandFromJson(const std::string& type, const std::string& data)
{
    const json body = data.empty() ? json::object() : json::parse(data, nullptr, false);
    if (body.is_discarded() || !body.is_object())
    {
        std::cerr << "cmd: el JSON de data no es un objeto válido\n";
        return std::nullopt;
    }
    const auto text = json{{"type", type}, {"id", 1}, {"data", body}}.dump();
    ErrorInfo error;
    const auto parsed = parseClientMessage(text, error);
    const auto* envelope = parsed ? std::get_if<CommandEnvelope>(&*parsed) : nullptr;
    if (!envelope)
    {
        std::cerr << "cmd: " << (error.message.empty() ? "no es un comando" : error.message) << " ("
                  << toString(error.code) << ")\n";
        return std::nullopt;
    }
    return envelope->command;
}

/// Atajos de `learn`: devuelve el JSON de `action` o nullopt si los argumentos no valen.
std::optional<json> learnAction(const std::vector<std::string>& words)
{
    if (words.size() < 2)
        return std::nullopt;
    if (words[0] == "mute")
        return json{{"kind", "setMute"}, {"channel", words[1]}};
    if (words[0] == "bypass")
        return json{{"kind", "setBypass"}, {"node", words[1]}};
    if (words[0] == "recall")
        return json{{"kind", "recallSnapshot"}, {"snapshot", words[1]}};
    if (words[0] == "step")
        return json{{"kind", "stepSnapshot"}, {"step", std::atoi(words[1].c_str()) < 0 ? -1 : 1}};
    return std::nullopt;
}

/// Atajos de WS-025 que se reducen a un comando. nullopt si `args.command` no es uno de ellos; `exitCode` = 2 si lo es
/// pero los argumentos no valen.
std::optional<Command> shortcutCommand(const Args& args, int& exitCode)
{
    const auto& a = args.positional;
    const auto channelAt = [&](std::size_t index)
    { return index < a.size() ? parseChannelId(a[index]) : std::nullopt; };
    const auto bad = [&](const char* usageText) -> std::optional<Command>
    {
        std::cerr << "Uso: backlinedsp-cli " << usageText << "\n";
        exitCode = 2;
        return std::nullopt;
    };
    const auto endpoint = [&](std::size_t index) { return index < a.size() ? parseEndpoint(a[index]) : std::nullopt; };

    if (args.command == "cmd")
    {
        if (a.empty() || a.size() > 2)
            return bad("cmd <type> [<json data>]");
        if (const auto command = commandFromJson(a[0], a.size() == 2 ? a[1] : std::string{}))
            return command;
        exitCode = 2;
        return std::nullopt;
    }
    if (args.command == "add-bus")
    {
        if (a.size() != 1)
            return bad("add-bus <nombre> [--width=1|2]");
        return ChannelAddBus{a[0], args.width, {}};
    }
    if (args.command == "send-add")
    {
        const auto channel = channelAt(0);
        if (!channel || a.size() != 2)
            return bad("send-add <canal> <chN|plN> [--pre]");
        SendAdd send;
        send.channelId = *channel;
        send.pre = args.pre;
        if (const auto bus = parseChannelId(a[1]))
            send.toBus = *bus;
        else if (const auto key = parsePluginId(a[1]))
            send.toSidechain = *key;
        else
            return bad("send-add <canal> <chN|plN> [--pre]");
        return send;
    }
    if (args.command == "connect" || args.command == "disconnect")
    {
        const auto channel = channelAt(0);
        const auto from = endpoint(1);
        const auto to = endpoint(2);
        if (!channel || !from || !to || a.size() != 3)
            return bad("connect|disconnect <canal> <desde> <hasta> [--sidechain]");
        const auto port = args.sidechain ? InputPort::Sidechain : InputPort::Main;
        if (args.command == "connect")
            return RoutingConnect{*channel, *from, *to, port};
        return RoutingDisconnect{*channel, *from, *to, port};
    }
    if (args.command == "to-linear")
    {
        const auto channel = channelAt(0);
        if (!channel || a.size() != 1)
            return bad("to-linear <canal>");
        return RoutingToLinear{*channel};
    }
    if (args.command == "show")
    {
        if (a.size() != 1 || (a[0] != "on" && a[0] != "off"))
            return bad("show <on|off>");
        return ShowSet{a[0] == "on"};
    }
    if (args.command == "panic") // WS-050 (a)
    {
        if (a.size() != 1 || (a[0] != "on" && a[0] != "off"))
            return bad("panic <on|off>");
        return PanicSet{a[0] == "on"};
    }
    if (args.command == "learn")
    {
        if (a.size() == 1 && a[0] == "cancel")
            return ControlLearnCancel{};
        if (!a.empty() && a[0] == "panic") // WS-050: la acción de pánico no lleva destino
        {
            if (a.size() > 2)
                return bad("learn panic [etiqueta]");
            return commandFromJson(
                "control.learn.start",
                json{{"action", {{"kind", "panic"}}}, {"label", a.size() == 2 ? a[1] : std::string{}}}.dump());
        }
        const auto action = learnAction(a);
        if (!action || a.size() > 3)
            return bad("learn <mute chN|bypass plN|recall snN|step +1|step -1|panic|cancel> [etiqueta]");
        return commandFromJson("control.learn.start",
                               json{{"action", *action}, {"label", a.size() == 3 ? a[2] : std::string{}}}.dump());
    }
    if (args.command == "devices")
        return ControlDevices{};
    if (args.command == "set-device")
    {
        if (a.size() != 1)
            return bad("set-device <id|nombre>");
        return ControlSetDevice{a[0]};
    }
    // --- WS-252 (b) ---
    if (args.command == "listen") // `listen` y `listen status` se resuelven en main(): no llegan aquí
    {
        const char* listenUsage =
            "listen [status] | listen set [<salida>[,<salida>]] [--point=pfl|afl] [--gain=<dB>] | listen clear";
        if (a.size() == 1 && a[0] == "clear")
            return ListenClear{};
        if (!a.empty() && a[0] == "set" && a.size() <= 2)
        {
            ListenSet set;
            if (a.size() == 2)
            {
                std::vector<int> outputs;
                std::stringstream list(a[1]);
                for (std::string item; std::getline(list, item, ',');)
                {
                    char* end = nullptr;
                    const long value = std::strtol(item.c_str(), &end, 10);
                    if (item.empty() || end == nullptr || *end != '\0')
                        return bad(listenUsage);
                    outputs.push_back(static_cast<int>(value));
                }
                set.out = std::move(outputs);
            }
            set.point = args.point;
            if (args.gainDb)
                set.gainDb = static_cast<float>(*args.gainDb);
            return set;
        }
        return bad(listenUsage);
    }
    // --- fin WS-252 (b) ---
    // --- WS-025 (b) ---
    if (args.command == "solo")
    {
        const auto channel = channelAt(0);
        if (!channel || a.size() != 2 || (a[1] != "on" && a[1] != "off"))
            return bad("solo <canal> <on|off>");
        return ChannelSolo{*channel, a[1] == "on"};
    }
    if (args.command == "reset-xruns")
        return AudioResetXruns{};
    if (args.command == "snapshot-colour")
    {
        const auto snapshot = a.empty() ? std::nullopt : parseSnapshotId(a[0]);
        if (!snapshot || a.size() != 2)
            return bad("snapshot-colour <snN> <#RRGGBB|none>");
        std::uint32_t argb = 0;
        if (a[1] != "none")
        {
            char* end = nullptr;
            const auto rgb = std::strtoul(a[1].c_str() + (a[1].size() > 0 && a[1][0] == '#' ? 1 : 0), &end, 16);
            if (end == nullptr || *end != '\0' || a[1].size() < 6)
                return bad("snapshot-colour <snN> <#RRGGBB|none>");
            argb = 0xFF000000u | static_cast<std::uint32_t>(rgb & 0xFFFFFFu);
        }
        return SnapshotSetColour{*snapshot, argb};
    }
    if (args.command == "snapshot-key")
    {
        const auto snapshot = a.empty() ? std::nullopt : parseSnapshotId(a[0]);
        if (!snapshot || a.size() > 2)
            return bad("snapshot-key <snN> [tecla]");
        return SnapshotSetKeyTrigger{*snapshot, a.size() == 2 ? a[1] : std::string{}};
    }
    if (args.command == "plugin-copy")
    {
        const auto plugin = a.empty() ? std::nullopt : parsePluginId(a[0]);
        const auto channel = channelAt(1);
        if (!plugin || !channel || a.size() < 2 || a.size() > 3)
            return bad("plugin-copy <plN> <canal> [slot]");
        PluginCopy copy;
        copy.nodeId = *plugin;
        copy.channelId = *channel;
        if (a.size() == 3)
            copy.slot = std::atoi(a[2].c_str());
        return copy;
    }
    // --- fin WS-025 (b) ---
    if (args.command == "blacklist")
        return ScannerBlacklist{};
    if (args.command == "unblacklist")
    {
        if (a.size() != 1)
            return bad("unblacklist <ruta>");
        return ScannerUnblacklist{a[0]};
    }
    return std::nullopt;
}

bool isWs025Shortcut(const std::string& command)
{
    for (const char* name : {"cmd", "add-bus", "send-add", "connect", "disconnect", "to-linear", "show", "learn",
                             "devices", "set-device", "blacklist", "unblacklist", "solo", "reset-xruns",
                             "snapshot-colour", "snapshot-key", "plugin-copy", "panic", "listen"}) // WS-050; WS-252
        if (command == name)
            return true;
    return false;
}
// --- fin WS-025 ---
} // namespace

int main(int argc, char** argv)
{
    const auto args = parseArgs(argc, argv);
    if (args.command.empty())
        return usage();

    std::uint16_t port = 0;
    std::string token;
    if (!resolveTarget(args, port, token))
        return 2;

    if (args.command == "health")
        return runHealth(port);
    if (args.command == "state")
        return runState(port, token);
    if (args.command == "scan")
        return runScan(port, token, args);
    if (args.command == "plugins")
        return runPlugins(port, token);
    if (args.command == "diagnostics") // WS-051
        return runDiagnostics(port, token, args);
    if (args.command == "loopback") // WS-054
        return runLoopback(port, token, args);
    // --- WS-038 ---
    if (args.command == "export-rfx" || args.command == "import-rfx")
    {
        const auto channel = args.positional.size() == 2 ? parseChannelId(args.positional[0]) : std::nullopt;
        if (!channel)
        {
            std::cerr << "Uso: " << args.command << " <canal: ch1> <archivo.RfxChain>\n";
            return 2;
        }
        if (args.command == "export-rfx")
            return runCommand(port, token, ChainExportRfx{*channel, args.positional[1], args.includeState});
        return runCommand(port, token, ChainImportRfx{*channel, args.positional[1]});
    }
    // --- fin WS-038 ---
    // --- WS-025 ---
    if (args.command == "shapes")
        return runShapes(port, token);
    if (args.command == "bindings")
        return runBindings(port, token);
    if (args.command == "listen" && (args.positional.empty() || args.positional[0] == "status")) // WS-252 (b)
        return runListenStatus(port, token);
    if (isWs025Shortcut(args.command))
    {
        int exitCode = 2;
        const auto command = shortcutCommand(args, exitCode);
        return command ? runCommand(port, token, *command) : exitCode;
    }
    // --- fin WS-025 ---
    if (args.command == "shutdown")
        return runCommand(port, token, EngineShutdown{!args.noSave});
    if (args.command == "set-param")
    {
        if (args.positional.size() != 3)
            return usage();
        const auto node = parsePluginId(args.positional[0]);
        const auto param = parseParamId(args.positional[1]);
        char* end = nullptr;
        const auto value = std::strtof(args.positional[2].c_str(), &end);
        if (!node || !param || end == args.positional[2].c_str() || *end != '\0')
        {
            std::cerr << "set-param: nodeId (pl2), paramId (1001) y valor (0..1) no válidos\n";
            return 2;
        }
        return runCommand(port, token, ParamSet{*node, *param, value});
    }
    return usage();
}
