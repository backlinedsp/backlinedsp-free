// Tests de WS-232: los avisos de carga del motor en lenguaje llano. Empiezan por DONDE («Canal 2 · Guitarra:», «Cue 1 ·
// ...», «Plugin «...» (canal 1 · Voz):», «Asignación MIDI CC 20 omni:»), dicen QUE estaba mal y QUE se hizo, sin ids
// internos (nd7, ch99, sn1, pl3, bd1) salvo AL FINAL entre paréntesis, sin nombres de claves JSON ni «v1». No cambian
// los codigos, los niveles ni el numero de avisos. Nombres de TEST_CASE en ASCII.

// OJO: la sesion de problemas se lee SIEMPRE desde una copia temporal (el motor real reescribe al cerrar la sesion
// cargada).

#include "TestTmp.h" // WS-336
#include "backlinedsp/session/SessionIo.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>

namespace fs = std::filesystem;
using namespace backlinedsp;

namespace
{
using json = nlohmann::ordered_json;

std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

/// Se lee SIEMPRE una copia temporal de la sesión de problemas: el motor real, al cerrarse con guardado, REESCRIBE la
/// sesión que tenía cargada (9973 -> 7800 bytes y un .bak) y el fixture del repositorio no puede cambiar.
SessionParseResult loadProblems()
{
    // WS-336: carpeta única por proceso y por llamada (ScratchDir: etiqueta + pid + contador), no `std::rand()`.
    const backlinedsp::testing::ScratchDir scratch("ws232");
    const auto copy = scratch.path() / "problems-copia.backline";
    fs::copy_file(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws232-problems.backline", copy,
                  fs::copy_options::overwrite_existing);
    return parseSession(readAll(copy));
}

std::vector<const SessionIssue*> issuesOf(const SessionParseResult& result, std::string_view code)
{
    std::vector<const SessionIssue*> found;
    for (const auto& issue : result.issues)
        if (issue.code == code)
            found.push_back(&issue);
    return found;
}

const SessionIssue* at(const SessionParseResult& result, std::string_view code, std::string_view pointer)
{
    for (const auto& issue : result.issues)
        if (issue.code == code && issue.pointer == pointer)
            return &issue;
    return nullptr;
}

/// Quita el cierre «(nd7, pl9).» con los ids internos de diagnóstico, si lo hay.
std::string withoutTrailingIds(std::string text)
{
    static const std::regex tail(R"( \(((ch|nd|sn|pl|bd)[0-9]+(, )?)+\)\.$)");
    static const std::regex quoted("\xC2\xAB[^\xC2]*\xC2\xBB"); // lo citado del archivo («rack:ch1») no cuenta
    return std::regex_replace(std::regex_replace(text, tail, "."), quoted, "");
}
} // namespace

TEST_CASE("ws232 the problem session raises many different load notices and none leaks an internal id or a key name",
          "[ws232][session]")
{
    const auto result = loadProblems();
    REQUIRE(result.session.has_value());
    std::set<std::string> codes;
    static const std::regex internalId(R"(\b(ch|nd|sn|pl|bd)[0-9]+\b)");
    // Nombres de claves JSON y jerga que el usuario no entiende.
    static const char* const forbidden[] = {
        "gainDb",          "outBus",      "busRole",       "busWidth",         "nextId", "sha256",
        "latencyBudgetMs", "inputGainDb", "schemaVersion", "\"kind\"",         "v1",     "JSON",
        "base64",          "key",         "#RRGGBB",       "contador interno", "firma",  "uni\xC3\xB3n de ramas"};
    static const std::regex where(
        "^(Canal [0-9]+|Cue [0-9]+|Plugin \xC2\xAB|Asignaci\xC3\xB3n |Control externo|El contador|El presupuesto|Esta "
        "sesi\xC3\xB3n)");
    int checked = 0;
    // Con WS232_DUMP=<archivo> se vuelcan todos los avisos (nivel, codigo, puntero y texto) para la evidencia.
    std::ofstream dump;
    if (const char* path = std::getenv("WS232_DUMP"))
        dump.open(path, std::ios::binary);
    for (const auto& issue : result.issues)
    {
        if (dump.is_open())
            dump << static_cast<int>(issue.severity) << '\t' << issue.code << '\t' << issue.pointer << '\t'
                 << issue.message << '\n';
        if (issue.severity == IssueSeverity::Info)
            continue;
        codes.insert(issue.code);
        INFO(issue.code << ": " << issue.message);
        const auto text = withoutTrailingIds(issue.message);
        CHECK_FALSE(std::regex_search(text, internalId)); // ningun id interno fuera del cierre entre parentesis
        for (const char* word : forbidden)
            CHECK(text.find(word) == std::string::npos);
        // Gramatica rota por composicion: «de plugin «», «a canal», dobles espacios, «. .», mayuscula tras dos puntos.
        for (const char* broken :
             {" de plugin \xC2\xAB", " a plugin \xC2\xAB", " de canal ", " a canal ", " de cue ", "  ", " . ", ". ."})
            CHECK(issue.message.find(broken) == std::string::npos);
        CHECK_FALSE(std::regex_search(issue.message, std::regex(": [A-Z]")));
        // Empiezan por DONDE; salvo los avisos agregados que ya nombran canales (inputGainClamped,
        // chainOutGainRetired).
        if (issue.code != "session.inputGainClamped" && issue.code != "session.chainOutGainRetired")
            CHECK(std::regex_search(issue.message, where));
        ++checked;
    }
    CHECK(checked >= 25);
    for (const char* expected :
         {"session.gainOutOfRange",     "session.inputGainClamped",    "session.chainOutGainRetired",
          "session.unknownChannelKind", "session.invalidBusWidth",     "session.busHasInput",
          "session.invalidBusRole",     "session.unknownBusRole",      "session.invalidRouting",
          "session.danglingReference",  "session.sidechainPort",       "session.duplicateNode",
          "session.missingField",       "session.invalidType",         "session.invalidConnection",
          "session.routingCycle",       "session.pluginStateEncoding", "session.pluginStateHash",
          "session.unknownScope",       "session.invalidColor",        "session.unknownTrigger",
          "session.invalidControl",     "session.ndAboveNext",         "session.badLatencyBudget",
          "session.foreignDataKept"})
    {
        INFO(expected);
        CHECK(codes.contains(expected));
    }
}

TEST_CASE("ws232 the notices say where, what was wrong and what was done, with the id only at the end",
          "[ws232][session]")
{
    const auto result = loadProblems();
    REQUIRE(result.session.has_value());
    const auto exact = [&](std::string_view code, std::string_view pointer, const std::string& expected)
    {
        const auto* issue = at(result, code, pointer);
        INFO(code << " " << pointer);
        REQUIRE(issue != nullptr);
        CHECK(issue->message == expected);
    };
    // Canales
    exact("session.gainOutOfRange", "/channels/0/gainDb",
          "Canal 1 \xC2\xB7 Voz: el nivel del fader guardado (+30,0 dB) pasa del m\xC3\xA1ximo permitido (+6,0 dB); se "
          "carga en "
          "+6,0 dB.");
    exact("session.unknownChannelKind", "/channels/4/kind",
          "Canal 5 \xC2\xB7 VCA: es de un tipo que esta versi\xC3\xB3n no conoce (\xC2\xABvca\xC2\xBB); funciona como "
          "un canal de "
          "entrada y se conserva al guardar.");
    exact("session.unknownBusRole", "/channels/2/busRole",
          "Canal 3 \xC2\xB7 Bus FX: tiene un papel de bus que esta versi\xC3\xB3n no conoce (\xC2\xAB"
          "monitor\xC2\xBB); se trata "
          "como un bus de "
          "efecto y se conserva al guardar.");
    exact("session.routingCycle", "/channels/2/outBus",
          "Canal 3 \xC2\xB7 Bus FX: su salida a otro bus (Canal 4 \xC2\xB7 Grupo guitarras) cerrar\xC3\xAD"
          "a un bucle; sale "
          "s\xC3\xB3lo por sus salidas f\xC3\xADsicas.");
    exact("session.danglingReference", "/channels/1/sends/3/to",
          "Canal 2 \xC2\xB7 Guitarra: un env\xC3\xADo iba a la entrada de sidechain de un plugin que no existe; se "
          "descarta el "
          "env\xC3\xADo (nd31, "
          "pl99).");
    exact("session.sidechainPort", "/channels/1/sends/4/to",
          "Canal 2 \xC2\xB7 Guitarra: un env\xC3\xADo va a la entrada de sidechain del plugin \xC2\xAB"
          "Sin key\xC2\xBB, que no tiene entrada de sidechain; "
          "se descarta el env\xC3\xADo (nd32).");
    exact("session.invalidBusRole", "/channels/0/busRole",
          "Canal 1 \xC2\xB7 Voz: no es un bus, as\xC3\xAD que no puede ser un grupo; se ignora.");
    exact("session.invalidBusWidth", "/channels/3/busWidth",
          "Canal 4 \xC2\xB7 Grupo guitarras: el ancho guardado del bus no es v\xC3\xA1lido (mono o est\xC3\xA9reo); se "
          "usa "
          "est\xC3\xA9reo.");
    // Ruteo
    exact(
        "session.danglingReference", "/channels/0/outBus",
        "Canal 1 \xC2\xB7 Voz: su salida a otro bus apunta a un canal que no existe; sale s\xC3\xB3lo por sus salidas "
        "f\xC3\xADsicas (ch99).");
    exact("session.duplicateNode", "/channels/1/nodes/2",
          "Canal 2 \xC2\xB7 Guitarra: hay dos nodos internos con el mismo identificador interno; se descarta el "
          "segundo (nd5).");
    // Cues
    exact("session.unknownScope", "/snapshots/0/scope",
          "Cue 1 \xC2\xB7 Cancion 1: su alcance es de una versi\xC3\xB3n que esta no "
          "conoce; se usa el "
          "alcance normal (todo) y se conserva al guardar.");
    // Globales
    exact("session.badLatencyBudget", "/latencyBudgetMs",
          "El presupuesto de latencia guardado no es v\xC3\xA1lido (debe estar entre 0 y 1000 ms); se ignora.");
}

TEST_CASE("ws232 plugin, control and cue notices name what the user sees", "[ws232][session]")
{
    const auto result = loadProblems();
    REQUIRE(result.session.has_value());
    // Plugin con su canal
    const auto* hash = at(result, "session.pluginStateHash", "/plugins/0/state");
    REQUIRE(hash != nullptr);
    CHECK(hash->message.find("Plugin \xC2\xAB") == 0);
    CHECK(hash->message.find("\xC2\xBB (canal 1 \xC2\xB7 Voz): su estado guardado est\xC3\xA1 da\xC3\xB1"
                             "ado") != std::string::npos);
    CHECK(hash->message.find("se carga sin estado.") != std::string::npos);
    // Asignaciones de control por su origen MIDI
    const auto controls = issuesOf(result, "session.invalidControl");
    REQUIRE(controls.size() == 4);
    bool pc = false, param = false, duplicate = false, osc = false;
    for (const auto* issue : controls)
    {
        const auto& m = issue->message;
        // un origen que no se lee: la asignación se llama por su posición y el motivo no cita el valor del archivo
        pc = pc || m.find("Asignaci\xC3\xB3n n.\xC2\xBA 7: su origen MIDI no es v\xC3\xA1lido") == 0;
        param =
            param ||
            m.find(
                "Asignaci\xC3\xB3n MIDI CC 7 canal 3: el par\xC3\xA1metro que mueve o su rango no son v\xC3\xA1lidos; "
                "se descarta.") == 0;
        duplicate = duplicate || m.find("repite el identificador de otra asignaci\xC3\xB3n; se descarta (bd1).") !=
                                     std::string::npos;
        osc = osc || m.find("Control externo (OSC): el puerto de entrada guardado no es v\xC3\xA1lido") == 0;
    }
    CHECK(pc);
    CHECK(param);
    CHECK(duplicate);
    CHECK(osc);
    // Cue con su nombre y los niveles de sus canales y envios
    const auto* cueGain = at(result, "session.gainOutOfRange", "/snapshots/0/channels/ch1/gainDb");
    REQUIRE(cueGain != nullptr);
    CHECK(cueGain->message.find("Cue 1 \xC2\xB7 Cancion 1: el nivel de Canal 1 \xC2\xB7 Voz guardado (+99,0 dB)") == 0);
    const auto* cueSend = at(result, "session.danglingReference", "/snapshots/1/sends");
    REQUIRE(cueSend != nullptr);
    CHECK(cueSend->message ==
          "Cue 2 \xC2\xB7 Cancion 2: guarda el nivel de un env\xC3\xADo que ya no existe; se descarta ese nivel "
          "(nd99).");
}

TEST_CASE("ws232 messages of a newer schema and of a session without problems", "[ws232][session]")
{
    auto doc = json::parse(readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws195-golden-known.backline"));
    doc["schemaVersion"] = 2;
    const auto newer = parseSession(doc.dump());
    REQUIRE(newer.session.has_value());
    const auto* issue = at(newer, "session.newerSchema", "/schemaVersion");
    REQUIRE(issue != nullptr);
    CHECK(issue->message ==
          "Esta sesi\xC3\xB3n se guard\xC3\xB3 con una versi\xC3\xB3n m\xC3\xA1s nueva de BacklineDSP. Se abre en "
          "s\xC3\xB3lo lectura: usa \xC2\xABGuardar como\xC2\xBB para conservarla (esquema 2; esta versi\xC3\xB3n "
          "entiende hasta 1).");
    // Una sesion sin problemas no avisa de nada (sus bytes siguen igual: lo comprueban los golden de WS-195).
    const auto clean = parseSession(readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws195-golden-known.backline"));
    REQUIRE(clean.session.has_value());
    CHECK(clean.issues.empty());
}

TEST_CASE("ws232 the problem session keeps the number, order, levels and pointers of its notices", "[ws232][session]")
{
    // El texto cambia; el codigo, el nivel, el puntero y el orden no. Lista de (nivel, codigo, puntero) de la sesion de
    // problemas, escrita al lado del cambio de textos (WS-232): si un cambio futuro mueve o pierde un aviso, falla
    // aquí.
    const auto result = loadProblems();
    REQUIRE(result.session.has_value());
    std::vector<std::string> seen;
    for (const auto& issue : result.issues)
        seen.push_back(std::string(issue.severity == IssueSeverity::Info      ? "I "
                                   : issue.severity == IssueSeverity::Warning ? "W "
                                                                              : "E ") +
                       issue.code + " " + issue.pointer);
    const std::vector<std::string> expected{"W session.gainOutOfRange /channels/0/gainDb",
                                            "W session.invalidBusRole /channels/0/busRole",
                                            "W session.gainOutOfRange /channels/1/inputGainDb",
                                            "W session.invalidRouting /channels/1/outBus",
                                            "W session.busHasInput /channels/2/in",
                                            "W session.unknownBusRole /channels/2/busRole",
                                            "W session.invalidBusWidth /channels/3/busWidth",
                                            "W session.unknownChannelKind /channels/4/kind",
                                            "W session.chainOutGainRetired /channels/2/chainOutGainDb",
                                            "W session.inputGainClamped /channels/0/inputGainDb",
                                            "W session.pluginStateHash /plugins/0/state",
                                            "W session.pluginStateEncoding /plugins/1/state/base64",
                                            "W session.unknownScope /snapshots/0/scope",
                                            "W session.invalidColor /snapshots/0/color",
                                            "W session.unknownTrigger /snapshots/0/trigger/midi/type",
                                            "W session.gainOutOfRange /snapshots/0/channels/ch1/gainDb",
                                            "W session.invalidControl /control",
                                            "W session.invalidControl /control",
                                            "W session.invalidControl /control",
                                            "W session.invalidControl /control",
                                            "W session.danglingReference /channels/0/outBus",
                                            "W session.duplicateNode /channels/1/nodes/2",
                                            "W session.danglingReference /channels/1/sends/0/from",
                                            "W session.danglingReference /channels/1/sends/2/to",
                                            "W session.danglingReference /channels/1/sends/3/to",
                                            "W session.sidechainPort /channels/1/sends/4/to",
                                            "W session.gainOutOfRange /channels/1/sends/5/gainDb",
                                            "W session.missingField /channels/1/sends/6",
                                            "W session.invalidType /channels/1/routing/6/from",
                                            "W session.danglingReference /channels/1/routing/7/from",
                                            "W session.invalidConnection /channels/1/routing/8",
                                            "W session.sidechainPort /channels/1/routing/9/port",
                                            "W session.sidechainPort /channels/1/routing/10/port",
                                            "W session.routingCycle /channels/2/outBus",
                                            "W session.routingCycle /channels/3/outBus",
                                            "W session.danglingReference /channels/3/chain/0",
                                            "W session.danglingReference /snapshots/1/sends",
                                            "W session.ndAboveNext /nextId/nd",
                                            "W session.badLatencyBudget /latencyBudgetMs",
                                            "W session.foreignDataKept "};
    CHECK(seen == expected);
}

// --- Ronda de QA: numero visible, nombres largos / vacios / con comillas ---
namespace
{
json goldenDoc()
{
    return json::parse(readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws195-golden-known.backline"));
}

const SessionIssue* firstOf(const SessionParseResult& result, std::string_view code)
{
    for (const auto& issue : result.issues)
        if (issue.code == code)
            return &issue;
    return nullptr;
}
} // namespace

TEST_CASE("ws232 the channel and cue numbers are the positions the interface shows, not the internal ids",
          "[ws232][session]")
{
    // Regla de la interfaz: ChannelsLogic.cpp (`r.number = ++number`) y channelPosition() de ChainState.cpp: posicion
    // en la sesion, desde 1. Cues: cueLabel(index + 1, ...). El golden ya tiene huecos de id (ch1, ch2, ch4, ch5).
    auto doc = goldenDoc();
    for (auto& channel : doc["channels"])
        if (channel["id"] == "ch4")
            channel["gainDb"] = 30.0; // es el 3.er canal de la sesion, con id ch4
    doc["snapshots"][1]["color"] = "rojo";
    auto text = doc.dump();
    const auto parsed = parseSession(text);
    REQUIRE(parsed.session.has_value());
    const auto* gain = firstOf(parsed, "session.gainOutOfRange");
    REQUIRE(gain != nullptr);
    CHECK(gain->message.find("Canal 3 \xC2\xB7 Bus FX: ") == 0); // no «Canal 4»
    // Un cue con id sn9 en 2.a posicion es el «Cue 2»
    auto doc2 = goldenDoc();
    doc2["snapshots"][1]["id"] = "sn9";
    doc2["snapshots"][1]["color"] = "rojo";
    doc2["nextId"]["sn"] = 10;
    const auto parsed2 = parseSession(doc2.dump());
    REQUIRE(parsed2.session.has_value());
    const auto* color = firstOf(parsed2, "session.invalidColor");
    REQUIRE(color != nullptr);
    CHECK(color->message.find("Cue 2 \xC2\xB7 Cancion 2: ") == 0); // no «Cue 9»
    // Y el nivel de un canal dentro de un cue nombra el canal por su posicion
    auto doc3 = goldenDoc();
    doc3["snapshots"][0]["channels"]["ch4"] = {{"gainDb", 99.0}, {"mute", false}};
    const auto parsed3 = parseSession(doc3.dump());
    REQUIRE(parsed3.session.has_value());
    const auto* cueGain = firstOf(parsed3, "session.gainOutOfRange");
    REQUIRE(cueGain != nullptr);
    CHECK(cueGain->message.find("el nivel de Canal 3 \xC2\xB7 Bus FX guardado") != std::string::npos);
}

TEST_CASE("ws232 long names are cut, empty names have a fallback and quotes in names do not break the text",
          "[ws232][session]")
{
    // Nombre de 200 caracteres (con tildes: se cuentan caracteres, no bytes): se recorta a 40 con «...» y el aviso es
    // corto.
    auto doc = goldenDoc();
    doc["channels"][0]["name"] = std::string(200, 'x');
    doc["channels"][0]["gainDb"] = 30.0;
    auto parsed = parseSession(doc.dump());
    REQUIRE(parsed.session.has_value());
    const auto* longName = firstOf(parsed, "session.gainOutOfRange");
    REQUIRE(longName != nullptr);
    CHECK(longName->message.find("Canal 1 \xC2\xB7 " + std::string(40, 'x') + "\xE2\x80\xA6: ") == 0);
    CHECK(longName->message.size() < 300);
    doc["channels"][0]["name"] = []
    {
        std::string accented;
        for (int i = 0; i < 100; ++i)
            accented += "\xC3\xB1"; // «n con tilde»: dos bytes cada una
        return accented;
    }();
    parsed = parseSession(doc.dump());
    const auto* accented = firstOf(parsed, "session.gainOutOfRange");
    REQUIRE(accented != nullptr);
    CHECK(accented->message.find("\xC3\xB1\xE2\x80\xA6: ") != std::string::npos); // el corte no parte un caracter
    CHECK(accented->message.size() < 300);

    // Canal sin nombre: «Canal 1», sin « · »
    doc["channels"][0]["name"] = "";
    parsed = parseSession(doc.dump());
    const auto* unnamed = firstOf(parsed, "session.gainOutOfRange");
    REQUIRE(unnamed != nullptr);
    CHECK(unnamed->message.find("Canal 1: ") == 0);
    // Cue sin nombre: «Cue 2»
    auto doc2 = goldenDoc();
    doc2["snapshots"][1]["name"] = "";
    doc2["snapshots"][1]["color"] = "rojo";
    const auto parsedCue = parseSession(doc2.dump());
    const auto* cue = firstOf(parsedCue, "session.invalidColor");
    REQUIRE(cue != nullptr);
    CHECK(cue->message.find("Cue 2: ") == 0);

    // Plugin sin nombre: nunca el uid; «Plugin sin nombre (VST3)»
    auto doc3 = goldenDoc();
    doc3["plugins"][0]["label"] = "";
    doc3["plugins"][0]["ref"]["name"] = "";
    doc3["plugins"][0]["ref"]["uid"] = "com.acme.eq.v2";
    doc3["plugins"][0]["state"]["sha256"] = std::string(64, '0');
    const auto parsed3 = parseSession(doc3.dump());
    const auto* noName = firstOf(parsed3, "session.pluginStateHash");
    REQUIRE(noName != nullptr);
    CHECK(noName->message.find("Plugin sin nombre (") == 0);
    CHECK(noName->message.find("com.acme") == std::string::npos);
    CHECK(noName->message.find("(canal 1 \xC2\xB7 Voz)") != std::string::npos);

    // Nombre de plugin con comillas «» propias: no rompen las del texto
    auto doc4 = goldenDoc();
    doc4["plugins"][0]["label"] = "EQ \xC2\xABvoz\xC2\xBB";
    doc4["plugins"][0]["state"]["sha256"] = std::string(64, '0');
    const auto parsed4 = parseSession(doc4.dump());
    const auto* quoted = firstOf(parsed4, "session.pluginStateHash");
    REQUIRE(quoted != nullptr);
    CHECK(quoted->message.find("Plugin \xC2\xAB"
                               "EQ \xE2\x80\xB9voz\xE2\x80\xBA\xC2\xBB (canal 1") == 0);
}
